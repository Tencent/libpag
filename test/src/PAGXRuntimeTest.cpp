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
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>
#include "pagx/LayoutContext.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGViewModelValueNumber.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/Drawable.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/runtime/MixUtils.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/tgfx.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/LayerBuilder.h"
#include "renderer/TextHolder.h"
#include "renderer/TextShaper.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Gradient.h"
#include "tgfx/layers/vectors/ImagePattern.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/TextSelector.h"
#include "utils/Baseline.h"
#include "utils/PAGXTestUtils.h"
#include "utils/TestUtils.h"

#ifdef TGFX_USE_OPENGL
#include "utils/GLHeaders.h"
#endif  // TGFX_USE_OPENGL

namespace pag {

/**
 * Test case: PAGScene registers itself with the source document on creation and unregisters on
 * destruction.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXRuntimeTest, PAGSceneLiveSceneRegistration) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  EXPECT_TRUE(doc->liveScenes.empty());

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(doc->liveScenes.size(), 1u);
  EXPECT_EQ(doc->liveScenes[0].lock().get(), file.get());

  file.reset();
  EXPECT_TRUE(doc->liveScenes.empty());

  auto file2 = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file2 != nullptr);
  EXPECT_EQ(file2->width(), 100.0f);
  EXPECT_EQ(file2->height(), 100.0f);
}
#endif

/**
 * Test case: PAGScene timeline lookup by name and identity sharing.
 */
PAGX_TEST(PAGXRuntimeTest, PAGSceneRejectsInvalidOutputView) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  doc->targetLayerId = "missing";
  doc->outputBounds = pagx::Rect::MakeXYWH(0, 0, 10, 10);
  EXPECT_EQ(pagx::PAGScene::Make(doc), nullptr);

  auto incomplete = pagx::PAGXDocument::Make(100, 100);
  incomplete->targetLayerId = "missing";
  EXPECT_EQ(pagx::PAGScene::Make(incomplete), nullptr);
}

PAGX_TEST(PAGXRuntimeTest, PAGSceneTimelineLookup) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto main = doc->makeNode<pagx::Animation>("main");
  main->duration = 60;
  main->frameRate = 60;
  doc->animations.push_back(main);

  auto hint = doc->makeNode<pagx::Animation>("hint");
  hint->duration = 30;
  hint->frameRate = 60;
  doc->animations.push_back(hint);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  auto ids = file->getAnimationIds();
  ASSERT_EQ(ids.size(), 2u);
  EXPECT_EQ(ids[0], "main");
  EXPECT_EQ(ids[1], "hint");

  auto t1 = file->getAnimation("main");
  auto t1Again = file->getAnimation("main");
  ASSERT_TRUE(t1 != nullptr);
  EXPECT_EQ(t1.get(), t1Again.get());
  EXPECT_EQ(t1->getId(), "main");
  EXPECT_EQ(t1->duration(), 1'000'000);

  auto t2 = file->getAnimation("hint");
  ASSERT_TRUE(t2 != nullptr);
  EXPECT_NE(t1.get(), t2.get());

  EXPECT_EQ(file->getAnimation("missing"), nullptr);

  auto def = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  EXPECT_EQ(def.get(), t1.get());
}

/**
 * Test case: PAGScene::Make refuses to build when applyLayout reported a cyclic external
 * composition reference, since the partially laid-out tree is inconsistent.
 */
PAGX_TEST(PAGXRuntimeTest, PAGSceneMakeNullOnLayoutCycle) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("comp");
  layer->width = 50;
  layer->height = 50;
  layer->externalDoc = doc;
  doc->layers.push_back(layer);

  auto scene = pagx::PAGScene::Make(doc);
  EXPECT_EQ(scene, nullptr);
  bool reportedCycle = false;
  for (const auto& error : doc->errors) {
    if (error.rfind("Cyclic external composition reference detected", 0) == 0) {
      reportedCycle = true;
    }
  }
  EXPECT_TRUE(reportedCycle);
  layer->externalDoc = nullptr;
}

/**
 * Test case: PAGSurface::MakeOffscreen creates a real GPU-backed surface with the requested size.
 */
PAGX_TEST(PAGXRuntimeTest, PAGSurfaceMakeOffscreen) {
  auto surface = pagx::PAGSurface::MakeOffscreen(64, 48);
  ASSERT_TRUE(surface != nullptr);
  EXPECT_EQ(surface->width(), 64);
  EXPECT_EQ(surface->height(), 48);

  EXPECT_EQ(pagx::PAGSurface::MakeOffscreen(0, 48), nullptr);
  EXPECT_EQ(pagx::PAGSurface::MakeOffscreen(64, -1), nullptr);
}

/**
 * Test case: wrapping a surface while its device is locked preserves ownership and supports Record.
 */
PAGX_TEST(PAGXRuntimeTest, PAGSurfaceWrapsMatchingDeviceWhileLocked) {
  auto device = Devices::MakeDefault();
  ASSERT_TRUE(device != nullptr);
  std::weak_ptr<tgfx::Device> weakDevice = device;
  std::weak_ptr<tgfx::Surface> weakSurface;
  std::shared_ptr<pagx::PAGSurface> wrapped;
  {
    DeviceLockScope scope(device);
    ASSERT_TRUE(static_cast<bool>(scope));
    auto surface = tgfx::Surface::Make(scope.context(), 64, 48);
    ASSERT_TRUE(surface != nullptr);
    weakSurface = surface;
    auto drawable = pagx::Drawable::MakeFrom(device, surface);
    ASSERT_TRUE(drawable != nullptr);
    EXPECT_EQ(drawable->getDevice(), device);
    EXPECT_EQ(drawable->getSurface(scope.context()), surface);
    wrapped = pagx::MakeFrom(device, surface);
    ASSERT_TRUE(wrapped != nullptr);
    EXPECT_EQ(wrapped->width(), 64);
    EXPECT_EQ(wrapped->height(), 48);
    auto scene = pagx::PAGScene::Make(pagx::PAGXDocument::Make(64, 48));
    ASSERT_TRUE(scene != nullptr);
    auto recording = pagx::Record(scope.context(), scene, wrapped);
    ASSERT_TRUE(recording != nullptr);
    scope.context()->submit(std::move(recording));
  }
  device.reset();
  EXPECT_FALSE(weakDevice.expired());
  EXPECT_FALSE(weakSurface.expired());
  wrapped.reset();
  EXPECT_TRUE(weakSurface.expired());
}

/**
 * Test case: both public and internal wrapping factories reject null arguments.
 */
PAGX_TEST(PAGXRuntimeTest, PAGSurfaceWrapRejectsNullInputs) {
  EXPECT_EQ(pagx::MakeFrom(nullptr, nullptr), nullptr);
  EXPECT_EQ(pagx::Drawable::MakeFrom(nullptr, nullptr), nullptr);
  auto device = Devices::MakeDefault();
  ASSERT_TRUE(device != nullptr);
  EXPECT_EQ(pagx::MakeFrom(device, nullptr), nullptr);
  EXPECT_EQ(pagx::Drawable::MakeFrom(device, nullptr), nullptr);
  DeviceLockScope scope(device);
  ASSERT_TRUE(static_cast<bool>(scope));
  auto surface = tgfx::Surface::Make(scope.context(), 64, 48);
  ASSERT_TRUE(surface != nullptr);
  EXPECT_EQ(pagx::MakeFrom(nullptr, surface), nullptr);
  EXPECT_EQ(pagx::Drawable::MakeFrom(nullptr, surface), nullptr);
}

// Excluded from the webgl lane via PAG_WEBGL_ONLY: Devices::MakeDefault() returns the same
// singleton on Emscripten's single global GL context, so a "mismatched device" scenario cannot
// be constructed there. Native GL builds keep this case. (WebGPU builds do not compile it:
// TGFX_USE_OPENGL is undefined there.)
#if defined(TGFX_USE_OPENGL) && !defined(PAG_WEBGL_ONLY)
/**
 * Test case: a surface created on one GL device is rejected when paired with another device.
 */
PAGX_TEST(PAGXRuntimeTest, PAGSurfaceWrapRejectsMismatchedDevice) {
  auto ownerDevice = Devices::MakeDefault();
  auto otherDevice = Devices::MakeDefault();
  ASSERT_TRUE(ownerDevice != nullptr);
  ASSERT_TRUE(otherDevice != nullptr);
  ASSERT_NE(ownerDevice.get(), otherDevice.get());
  DeviceLockScope scope(ownerDevice);
  ASSERT_TRUE(static_cast<bool>(scope));
  auto surface = tgfx::Surface::Make(scope.context(), 64, 48);
  ASSERT_TRUE(surface != nullptr);
  EXPECT_EQ(pagx::MakeFrom(otherDevice, surface), nullptr);
  EXPECT_EQ(pagx::Drawable::MakeFrom(otherDevice, surface), nullptr);
  EXPECT_TRUE(pagx::MakeFrom(ownerDevice, surface) != nullptr);
}
#endif

/**
 * Test case: advancing a top-level alpha animation produces distinct rendered frames over time.
 */
PAGX_PIXEL_TEST(PAGXRuntimeTest, AdvanceRendersDistinctFrames) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 200;
  layer->height = 200;
  doc->layers.push_back(layer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 200;
  rect->size.height = 200;
  layer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("fade");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "L";
  anim->objects.push_back(obj);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  obj->channels.push_back(alphaProp);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);

  auto surface = pagx::PAGSurface::MakeOffscreen(200, 200);
  ASSERT_TRUE(surface != nullptr);

  // Frame 0: t=0, alpha=0.
  timeline->apply(1.0f);
  ASSERT_TRUE(file->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AdvanceRendersDistinctFrames_0"));

  // Frame 1: advance 0.5s -> alpha=0.5.
  timeline->advanceAndApply(500'000);
  ASSERT_TRUE(file->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AdvanceRendersDistinctFrames_1"));

  // Frame 2: advance another 0.5s -> alpha=1.0.
  timeline->advanceAndApply(500'000);
  ASSERT_TRUE(file->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AdvanceRendersDistinctFrames_2"));
}

/**
 * Test case: PAGScene::draw() with autoClear=false overlays the scene content onto existing
 * surface pixels instead of clearing the surface first.
 */
PAGX_PIXEL_TEST(PAGXRuntimeTest, PAGSceneDrawAutoClearOverlay) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  doc->layers.push_back(layer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  layer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>("S");
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("main");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "L";
  anim->objects.push_back(obj);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(alphaProp);

  auto* colorObj = doc->makeNode<pagx::AnimationObject>();
  colorObj->target = "S";
  anim->objects.push_back(colorObj);
  auto* colorProp = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorProp->name = "color";
  pagx::Color red{1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  colorProp->keyframes.push_back({0, red, pagx::KeyframeInterpolationType::Hold, {}, {}});
  colorObj->channels.push_back(colorProp);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(1.0f);

  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);

  // Draw with autoClear=true: semi-transparent red square on cleared (black) surface.
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/PAGSceneDrawAutoClearOverlay_red"));

  // Change animation to semi-transparent green and draw with autoClear=true: green replaces red.
  pagx::Color green{0.0f, 1.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  colorProp->keyframes[0].value = green;
  timeline->apply(1.0f);
  ASSERT_TRUE(scene->draw(surface, true));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/PAGSceneDrawAutoClearOverlay_green"));

  // Reset to semi-transparent red, draw with autoClear=false: red is composited (SrcOver) on top
  // of the green, producing a blended color (yellowish) that differs from both pure red and green.
  colorProp->keyframes[0].value = red;
  timeline->apply(1.0f);
  ASSERT_TRUE(scene->draw(surface, false));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/PAGSceneDrawAutoClearOverlay_overlay"));
}

/**
 * Test case: PAGSurface::MakeFrom(BackendTexture) creates a surface that can render PAGScene
 * content and produce a correct screenshot.
 *
 * GL-specific: this exercises the GL-backed BackendTexture path (external GLTextureInfo + share-
 * context adoption). No equivalent public API exists yet on non-GL backends. The following two
 * test cases are gated on TGFX_USE_OPENGL until Metal-friendly BackendTexture APIs are
 * introduced.
 */
#ifdef TGFX_USE_OPENGL
PAGX_PIXEL_TEST(PAGXRuntimeTest, PAGSurfaceFromBackendTexture) {
  const int width = 100;
  const int height = 100;

  // Hold the device lock across texture + surface creation (GL needs a current context there),
  // then release before PAGScene::draw() below, which acquires the device on its own. The device
  // is created once and reused by the cleanup block below: on the GL backend every
  // Devices::MakeDefault() builds a new, non-sharing GL context, so deleting the texture under a
  // different device would be a silent no-op on the creating context.
  tgfx::GLTextureInfo textureInfo = {};
  std::shared_ptr<pagx::PAGSurface> surface = nullptr;
  auto device = pag::Devices::MakeDefault();
  ASSERT_TRUE(device != nullptr);
  {
    pag::DeviceLockScope deviceLock(device);
    ASSERT_TRUE(static_cast<bool>(deviceLock));
    CreateGLTexture(deviceLock.context(), width, height, &textureInfo);
    auto backendTexture = ToBackendTexture(textureInfo, width, height);
    surface = pagx::PAGSurface::MakeFrom(backendTexture, pag::ImageOrigin::TopLeft);
  }
  ASSERT_TRUE(surface != nullptr);
  EXPECT_EQ(surface->width(), width);
  EXPECT_EQ(surface->height(), height);

  auto doc = pagx::PAGXDocument::Make(width, height);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = width;
  layer->height = height;
  doc->layers.push_back(layer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = width;
  rect->size.height = height;
  layer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>("S");
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("main");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "S";
  anim->objects.push_back(obj);
  auto* prop = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  prop->name = "color";
  pagx::Color blue{0.0f, 0.0f, 1.0f, 1.0f, pagx::ColorSpace::SRGB};
  prop->keyframes.push_back({0, blue, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(prop);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(1.0f);

  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/PAGSurfaceFromBackendTexture"));

  {
    // Lock the same device that created the texture (see the comment at the top of this test).
    pag::DeviceLockScope lock(device);
    ASSERT_TRUE(static_cast<bool>(lock));
    glDeleteTextures(1, &textureInfo.id);
  }
}

/**
 * Test case: PAGSurface::MakeFrom(BackendRenderTarget) creates a surface that can render PAGScene
 * content and produce a correct screenshot.
 */
PAGX_PIXEL_TEST(PAGXRuntimeTest, PAGSurfaceFromBackendRenderTarget) {
  const int width = 100;
  const int height = 100;

  // Hold the device lock across GL object + surface creation (GL needs a current context there),
  // then release before PAGScene::draw() below, which acquires the device on its own. The device
  // is created once and reused by the cleanup block below: on the GL backend every
  // Devices::MakeDefault() builds a new, non-sharing GL context, so deleting the GL objects under
  // a different device would be a silent no-op on the creating context.
  tgfx::GLTextureInfo textureInfo = {};
  GLuint fbo = 0;
  std::shared_ptr<pagx::PAGSurface> surface = nullptr;
  auto device = pag::Devices::MakeDefault();
  ASSERT_TRUE(device != nullptr);
  {
    pag::DeviceLockScope deviceLock(device);
    ASSERT_TRUE(static_cast<bool>(deviceLock));
    CreateGLTexture(deviceLock.context(), width, height, &textureInfo);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureInfo.id, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    pag::GLFrameBufferInfo fbInfo = {};
    fbInfo.id = fbo;
    fbInfo.format = GL_RGBA8;
    pag::BackendRenderTarget backendRT(fbInfo, width, height);
    surface = pagx::PAGSurface::MakeFrom(backendRT, pag::ImageOrigin::TopLeft);
  }
  ASSERT_TRUE(surface != nullptr);
  EXPECT_EQ(surface->width(), width);
  EXPECT_EQ(surface->height(), height);

  auto doc = pagx::PAGXDocument::Make(width, height);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = width;
  layer->height = height;
  doc->layers.push_back(layer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = width;
  rect->size.height = height;
  layer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>("S");
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("main");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "S";
  anim->objects.push_back(obj);
  auto* prop = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  prop->name = "color";
  pagx::Color green{0.0f, 1.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  prop->keyframes.push_back({0, green, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(prop);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(1.0f);

  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/PAGSurfaceFromBackendRenderTarget"));

  {
    // Lock the same device that created the GL objects (see the comment at the top of this test).
    pag::DeviceLockScope lock(device);
    ASSERT_TRUE(static_cast<bool>(lock));
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &textureInfo.id);
  }
}
#endif  // TGFX_USE_OPENGL

/**
 * Test case: EvaluateKeyframeSequence treats KeyframeInterpolationType::None identically to Hold,
 * holding the left keyframe value across the segment instead of interpolating linearly toward the
 * right keyframe. This locks the None == Hold semantics so it cannot silently drift back to linear.
 */
PAGX_TEST(PAGXRuntimeTest, NoneInterpolationHoldsValue) {
  std::vector<pagx::Keyframe<float>> keyframes;
  keyframes.push_back({0, 10.0f, pagx::KeyframeInterpolationType::None, {}, {}});
  keyframes.push_back({60, 20.0f, pagx::KeyframeInterpolationType::None, {}, {}});

  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence(keyframes, 0.0), 10.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence(keyframes, 30.0), 10.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence(keyframes, 59.0), 10.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence(keyframes, 60.0), 20.0f);

  std::vector<pagx::Keyframe<float>> linear;
  linear.push_back({0, 10.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  linear.push_back({60, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence(linear, 30.0), 15.0f);
}

/**
 * Test case: matrix interpolation has two spellings and the channel picks one. With
 * pivotInterpolation the transient translation is spelled from the target pose's fixed point, so a
 * rotation happens in place (SVG transform animations). Without it the decomposed translation
 * interpolates linearly, which is what CSS transforms expect.
 */
PAGX_TEST(PAGXRuntimeTest, MatrixInterpolationRespectsPivotFlag) {
  // rotate(90) about (50,50): fixed point is the shape centre.
  auto rotateAboutCenter = pagx::Matrix::Translate(50.0f, 50.0f) * pagx::Matrix::Rotate(90.0f) *
                           pagx::Matrix::Translate(-50.0f, -50.0f);
  std::vector<pagx::Keyframe<pagx::Matrix>> centerTrack;
  centerTrack.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  centerTrack.push_back({60, rotateAboutCenter, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto pivotMid = pagx::EvaluateKeyframeSequence(centerTrack, 30.0, true);
  EXPECT_NEAR(pivotMid.a, 0.7071f, 1e-2f);
  EXPECT_NEAR(pivotMid.tx, 50.0f, 0.5f);
  EXPECT_NEAR(pivotMid.ty, -20.71f, 0.5f);

  auto linearMid = pagx::EvaluateKeyframeSequence(centerTrack, 30.0, false);
  EXPECT_NEAR(linearMid.a, 0.7071f, 1e-2f);
  EXPECT_NEAR(linearMid.tx, 50.0f, 0.5f);
  EXPECT_NEAR(linearMid.ty, 0.0f, 0.5f);

  // none -> translate(50,50) rotate(90): the CSS spelling moves the pose to (25,25) halfway, while
  // the fixed-point spelling (that pose's fixed point is (0,50)) swings it along an arc.
  auto cssTarget = pagx::Matrix::Translate(50.0f, 50.0f) * pagx::Matrix::Rotate(90.0f);
  std::vector<pagx::Keyframe<pagx::Matrix>> cssTrack;
  cssTrack.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  cssTrack.push_back({60, cssTarget, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto cssMid = pagx::EvaluateKeyframeSequence(cssTrack, 30.0, false);
  EXPECT_NEAR(cssMid.tx, 25.0f, 0.5f);
  EXPECT_NEAR(cssMid.ty, 25.0f, 0.5f);

  auto pivotCssMid = pagx::EvaluateKeyframeSequence(cssTrack, 30.0, true);
  EXPECT_NEAR(pivotCssMid.tx, 35.36f, 0.5f);
  EXPECT_NEAR(pivotCssMid.ty, 14.64f, 0.5f);
}

// Known gap against the CSS reciprocal-space result, in CSS pixels: PAGX's Value space lands on
// 600px at the midpoint of a 1000px -> 200px `perspective` channel, while a browser renders the
// harmonic mean 333.33px. This is the distance between the two spaces as the test observes it today,
// NOT a value the test should keep asserting: `feature/mite085_perspective_interp` adds
// `KeyframeInterpolationSpace::Reciprocal` and drives the channel in that space, which closes the
// gap. Re-derive this constant (and turn the assertion into an equality against the CSS midpoint)
// when that lands; until then it pins today's behaviour so a silent drift on either side shows up.
static constexpr float RECIPROCAL_KNOWN_GAP_PX = 266.6667f;

/**
 * Test case: a `perspective` distance channel interpolates the distance itself in PAGX's Value space,
 * while CSS interpolates its reciprocal. Exporting the two endpoint keys alone therefore matches at
 * the keys and diverges in between (measured ~0.82 SSIM on the mid frames of
 * `resources/pagx_to_html/animations/layer/12_perspective.pagx`), which is the gap the Reciprocal
 * interpolation space has to close.
 */
PAGX_TEST(PAGXRuntimeTest, PerspectiveChannelInterpolatesDistanceNotReciprocal) {
  const std::vector<pagx::Keyframe<float>> keys = {
      {0, 1000.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 200.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };

  // Value space (the default, and the space every channel starts in): the distance itself is what
  // interpolates, so the midpoint is the arithmetic mean.
  const double valueMidpoint = pagx::EvaluateKeyframeSequence(keys, 30.0);
  EXPECT_NEAR(valueMidpoint, 600.0, 0.01) << "Value space interpolates the distance linearly";

  // What a browser renders for the same pair of `perspective` keyframes: the reciprocal of the
  // distance is what interpolates, so the midpoint is the harmonic mean of the endpoints.
  const float cssMidpoint = 1.0f / ((1.0f / 1000.0f + 1.0f / 200.0f) * 0.5f);
  EXPECT_NEAR(cssMidpoint, 333.33f, 0.05f);

  // Both endpoints are pinned above, so this only fails when the Value-space result drifts: it
  // records the known gap between the two spaces rather than a correct value.
  const float gapPx = static_cast<float>(valueMidpoint) - cssMidpoint;
  EXPECT_NEAR(gapPx, RECIPROCAL_KNOWN_GAP_PX, 0.5f)
      << "Known gap between Value space and the CSS reciprocal space; re-derive "
         "kReciprocalKnownGapPx once the Reciprocal interpolation space lands";
}

/**
 * Test case: a perspective distance mixes its projection coefficient -1/d instead of the distance,
 * so a distance going from 1000 to 200 passes through 333.33 at the midpoint instead of 600. This is
 * how a browser interpolates the perspective() transform function, and it is the only channel that
 * blends this way.
 */
PAGX_TEST(PAGXRuntimeTest, PerspectiveKeyframesBlendTheProjectionCoefficient) {
  std::vector<pagx::Keyframe<float>> keyframes;
  keyframes.push_back({0, 1000.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  keyframes.push_back({60, 200.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  EXPECT_NEAR(pagx::EvaluatePerspectiveSequence(keyframes, 30.0), 333.3333f, 0.001f);
  // The same keys read by a channel that does not carry a projection blend the distances.
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence(keyframes, 30.0), 600.0f);

  // Bezier easing shapes the same fraction, so an identity curve reproduces the linear result.
  std::vector<pagx::Keyframe<float>> eased;
  eased.push_back({0, 1000.0f, pagx::KeyframeInterpolationType::Bezier, {0.5f, 0.5f}, {}});
  eased.push_back({60, 200.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.5f, 0.5f}});
  EXPECT_NEAR(pagx::EvaluatePerspectiveSequence(eased, 30.0), 333.3333f, 0.001f);

  // The projection mix is shared with the component writer, so a weighted write agrees with a
  // keyframe blend at the same fraction.
  EXPECT_NEAR(pagx::MixPerspectiveDistance(1000.0f, 200.0f, 0.5f), 333.3333f, 0.001f);
  EXPECT_FLOAT_EQ(pagx::MixPerspectiveDistance(500.0f, 500.0f, 0.25f), 500.0f);
  // An easing that overshoots past the no-projection end has no coefficient to continue into, so it
  // stops there instead of returning a negative, behind-the-camera distance.
  EXPECT_FLOAT_EQ(pagx::MixPerspectiveDistance(0.0f, 200.0f, -1.0f), 0.0f);
}

/**
 * Test case: perspective 0 means no projection, which is the coefficient 0, i.e. the infinite
 * distance end of the coefficient space. A segment touching it stays continuous there instead of
 * snapping to a near camera: blending 0 with 200 halfway yields 400, and one frame in yields a
 * distance far beyond the endpoint.
 */
PAGX_TEST(PAGXRuntimeTest, PerspectiveZeroIsTheInfiniteDistanceEnd) {
  std::vector<pagx::Keyframe<float>> keyframes;
  keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  keyframes.push_back({60, 200.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  EXPECT_NEAR(pagx::EvaluatePerspectiveSequence(keyframes, 30.0), 400.0f, 0.001f);
  // Frame 1 of 60 holds a sixtieth of the target coefficient, i.e. d = 12000: still almost no
  // projection, where a linear distance blend would already sit at d = 3.33.
  EXPECT_NEAR(pagx::EvaluatePerspectiveSequence(keyframes, 1.0), 12000.0f, 1.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluatePerspectiveSequence(keyframes, 0.0), 0.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluatePerspectiveSequence(keyframes, 60.0), 200.0f);
}

/**
 * Test case: a negative distance is not a projection, so a keyframe holding one reads as "no
 * projection" at an endpoint and in a hold segment too, not only inside a blended segment. Without
 * that, the renderer would reject the raw negative value and freeze the pose for that frame.
 */
PAGX_TEST(PAGXRuntimeTest, PerspectiveFoldsANegativeKeyIntoNoProjection) {
  std::vector<pagx::Keyframe<float>> leading;
  leading.push_back({0, -45.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  leading.push_back({60, 45.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  // The first frame reads as no projection, continuous with the segment that follows rather than a
  // value the renderer drops.
  EXPECT_FLOAT_EQ(pagx::EvaluatePerspectiveSequence(leading, 0.0), 0.0f);
  EXPECT_NEAR(pagx::EvaluatePerspectiveSequence(leading, 1.0), 2700.0f, 1.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluatePerspectiveSequence(leading, 60.0), 45.0f);

  std::vector<pagx::Keyframe<float>> trailing;
  trailing.push_back({0, 45.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  trailing.push_back({60, -45.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  EXPECT_FLOAT_EQ(pagx::EvaluatePerspectiveSequence(trailing, 60.0), 0.0f);

  // A hold segment returns the held value through the same normalization.
  std::vector<pagx::Keyframe<float>> hold;
  hold.push_back({0, -45.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  hold.push_back({60, 45.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  EXPECT_FLOAT_EQ(pagx::EvaluatePerspectiveSequence(hold, 30.0), 0.0f);
}

/**
 * Test case: a channel named "perspective" blends its keyframes through the projection coefficient
 * end to end, while the other channels of the same object keep blending their values.
 */
PAGX_TEST(PAGXRuntimeTest, PerspectiveChannelBlendsThroughEvaluation) {
  std::string xml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<pagx width=\"320\" height=\"200\">\n"
      "  <Layer id=\"box\" x=\"120\" y=\"60\" width=\"80\" height=\"80\" rotationY=\"45\">\n"
      "    <Rectangle left=\"0\" right=\"0\" top=\"0\" bottom=\"0\"/>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"pull\" duration=\"60\" frameRate=\"60\" loop=\"once\">\n"
      "      <Object target=\"box\">\n"
      "        <Channel name=\"perspective\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"1000\" interpolation=\"linear\"/>\n"
      "          <Key time=\"60\" value=\"200\"/>\n"
      "        </Channel>\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\" interpolation=\"linear\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  ASSERT_EQ(animation->objects.size(), 1u);
  pagx::Channel* perspective = nullptr;
  pagx::Channel* alpha = nullptr;
  for (auto* channel : animation->objects.front()->channels) {
    if (channel->name == "perspective") {
      perspective = channel;
    } else if (channel->name == "alpha") {
      alpha = channel;
    }
  }
  ASSERT_NE(perspective, nullptr);
  ASSERT_NE(alpha, nullptr);
  EXPECT_NEAR(std::get<float>(perspective->evaluateAt(pagx::Frame{30})), 333.3333f, 0.001f);
  EXPECT_FLOAT_EQ(std::get<float>(alpha->evaluateAt(pagx::Frame{30})), 0.5f);
}

/**
 * Test case: a weighted write to the perspective channel — the path a timeline crossfade and a
 * weighted data bind take — mixes the projection coefficient like a keyframe blend does. A write
 * that starts at no perspective lands on twice the target distance halfway, and one that starts at
 * 1000 lands on 333.33. A negative distance is rejected and leaves the pose untouched.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXRuntimeTest, PerspectiveComponentWriteMixesTheProjectionCoefficient) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  pagx::KeyValue value;

  // Half of the target coefficient from no perspective: 1 / (0.5 / 200) = 400.
  ASSERT_TRUE(binding->apply(layer, "perspective", pagx::KeyValue{200.0f}, 0.5f));
  ASSERT_TRUE(binding->read(layer, "perspective", &value));
  EXPECT_NEAR(std::get<float>(value), 400.0f, 0.01f);

  // A full write replaces the distance, then half of the new coefficient reads back as 333.33.
  ASSERT_TRUE(binding->apply(layer, "perspective", pagx::KeyValue{1000.0f}, 1.0f));
  ASSERT_TRUE(binding->apply(layer, "perspective", pagx::KeyValue{200.0f}, 0.5f));
  ASSERT_TRUE(binding->read(layer, "perspective", &value));
  EXPECT_NEAR(std::get<float>(value), 333.3333f, 0.01f);

  // A negative distance is not a projection, so the write is rejected and the distance stays.
  ASSERT_TRUE(binding->read(layer, "perspective", &value));
  auto unchanged = std::get<float>(value);
  EXPECT_FALSE(binding->apply(layer, "perspective", pagx::KeyValue{-1.0f}, 1.0f));
  ASSERT_TRUE(binding->read(layer, "perspective", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), unchanged);
}
#endif

/**
 * Test case: EvaluateKeyframeSegment evaluates a single keyframe pair at the boundary and mid
 * point for each interpolation mode. Hold/None always return the left value, Linear returns exact
 * lerp, and Bezier returns the eased lerp (clamped with handles, linear fallback without handles).
 */
PAGX_TEST(PAGXRuntimeTest, EvaluateKeyframeSegmentBasic) {
  pagx::Keyframe<float> left{0, 10.0f};
  pagx::Keyframe<float> right{60, 40.0f};

  // Midpoint t = 0.5 between frame 0 and frame 60.
  double mid = 30.0;
  double progress = (mid - static_cast<double>(left.time)) /
                    (static_cast<double>(right.time) - static_cast<double>(left.time));

  auto eval = [&]() {
    return std::get<float>(pagx::EvaluateKeyframeSegment(
        left.value, right.value, progress, left.interpolation, &left.bezierOut, &right.bezierIn));
  };

  // Hold / None: left value throughout the segment.
  left.interpolation = pagx::KeyframeInterpolationType::Hold;
  EXPECT_FLOAT_EQ(eval(), 10.0f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::EvaluateKeyframeSegment(left.value, right.value, 1.0,
                                                                left.interpolation)),
                  10.0f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::EvaluateKeyframeSegment(left.value, right.value, 1.5,
                                                                left.interpolation)),
                  10.0f);
  left.interpolation = pagx::KeyframeInterpolationType::None;
  EXPECT_FLOAT_EQ(eval(), 10.0f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::EvaluateKeyframeSegment(left.value, right.value, 1.0,
                                                                left.interpolation)),
                  10.0f);

  // Linear: exact lerp — midpoint yields 25.0.
  left.interpolation = pagx::KeyframeInterpolationType::Linear;
  EXPECT_FLOAT_EQ(eval(), 25.0f);

  // Bezier with identity curve (control points on diagonal) behaves like linear.
  left.interpolation = pagx::KeyframeInterpolationType::Bezier;
  left.bezierOut = {0.5f, 0.5f};
  right.bezierIn = {0.5f, 0.5f};
  EXPECT_FLOAT_EQ(eval(), 25.0f);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::EvaluateKeyframeSegment(
          left.value, right.value, 1.5, left.interpolation, &left.bezierOut, &right.bezierIn)),
      40.0f);

  // Missing handles fall back to linear interpolation and extrapolate outside [0, 1].
  left.bezierOut = {};
  right.bezierIn = {};
  EXPECT_FLOAT_EQ(eval(), 25.0f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::EvaluateKeyframeSegment(left.value, right.value, 1.5,
                                                                left.interpolation)),
                  55.0f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::EvaluateKeyframeSegment(left.value, right.value, -0.5,
                                                                left.interpolation)),
                  -5.0f);
}

/**
 * Test case: EvaluateKeyframeSegment holds discrete value types — bool, int, string, and ImageRef
 * — at the left value regardless of interpolation type.
 */
PAGX_TEST(PAGXRuntimeTest, EvaluateKeyframeSegmentDiscreteTypes) {
  pagx::KeyValue leftBool = true;
  pagx::KeyValue rightBool = false;
  pagx::KeyValue result = pagx::EvaluateKeyframeSegment(leftBool, rightBool, 0.5,
                                                        pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<bool>(result), true);
  result = pagx::EvaluateKeyframeSegment(leftBool, rightBool, 0.5,
                                         pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(std::get<bool>(result), true);
  result = pagx::EvaluateKeyframeSegment(leftBool, rightBool, 1.0,
                                         pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(std::get<bool>(result), true);
  result = pagx::EvaluateKeyframeSegment(leftBool, rightBool, 1.0,
                                         pagx::KeyframeInterpolationType::None);
  EXPECT_EQ(std::get<bool>(result), true);

  pagx::KeyValue leftInt = 42;
  pagx::KeyValue rightInt = 99;
  result = pagx::EvaluateKeyframeSegment(leftInt, rightInt, 0.5,
                                         pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<int>(result), 42);
  result =
      pagx::EvaluateKeyframeSegment(leftInt, rightInt, 1.0, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(std::get<int>(result), 42);

  pagx::KeyValue leftStr = std::string("hello");
  pagx::KeyValue rightStr = std::string("world");
  result = pagx::EvaluateKeyframeSegment(leftStr, rightStr, 0.5,
                                         pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<std::string>(result), "hello");
  result =
      pagx::EvaluateKeyframeSegment(leftStr, rightStr, 1.0, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(std::get<std::string>(result), "hello");

  pagx::KeyValue leftImg = pagx::ImageRef{"img_a"};
  pagx::KeyValue rightImg = pagx::ImageRef{"img_b"};
  result = pagx::EvaluateKeyframeSegment(leftImg, rightImg, 0.5,
                                         pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<pagx::ImageRef>(result).id, "img_a");
  result =
      pagx::EvaluateKeyframeSegment(leftImg, rightImg, 1.0, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(std::get<pagx::ImageRef>(result).id, "img_a");
}

/**
 * Test case: EvaluateKeyframeSegment interpolates Color between two SRGB values at midpoint.
 */
PAGX_TEST(PAGXRuntimeTest, EvaluateKeyframeSegmentColor) {
  pagx::KeyValue leftColor = pagx::Color{0.2f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  pagx::KeyValue rightColor = pagx::Color{1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  pagx::KeyValue result = pagx::EvaluateKeyframeSegment(leftColor, rightColor, 0.5,
                                                        pagx::KeyframeInterpolationType::Linear);
  auto color = std::get<pagx::Color>(result);
  EXPECT_GT(color.red, 0.2f);
  EXPECT_LT(color.red, 1.0f);
}

/**
 * Test case: EvaluateKeyframeSegment interpolates Matrix via decomposition at midpoint.
 */
PAGX_TEST(PAGXRuntimeTest, EvaluateKeyframeSegmentMatrix) {
  pagx::KeyValue leftMat = pagx::Matrix{2.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f};
  pagx::KeyValue rightMat = pagx::Matrix{4.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f};
  pagx::KeyValue result = pagx::EvaluateKeyframeSegment(leftMat, rightMat, 0.5,
                                                        pagx::KeyframeInterpolationType::Linear);
  auto mat = std::get<pagx::Matrix>(result);
  EXPECT_GT(mat.a, 2.0f);
  EXPECT_LT(mat.a, 4.0f);
}

/**
 * Test case: EvaluateKeyframeSegment returns the left value when the two KeyValue types differ.
 */
PAGX_TEST(PAGXRuntimeTest, EvaluateKeyframeSegmentTypeMismatch) {
  pagx::KeyValue leftFloat = 10.0f;
  pagx::KeyValue leftInt = 42;
  pagx::KeyValue result = pagx::EvaluateKeyframeSegment(leftFloat, leftInt, 0.5,
                                                        pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(result, leftFloat);
}

/**
 * Test case: AnimationTimeline.evaluationOffset shifts the evaluation point of an animation
 * so its content is delayed relative to the timeline's own clock. The animation uses two Hold
 * keyframes (green at frame 0, red at frame 10). With evaluationOffset = 5, the timeline
 * clock reaches frame 10 at 167ms but the shifted evaluation is at frame 5 (still green); by
 * 250ms evaluation passes frame 10 (red). This confirms the offset affects content timing without
 * altering the timeline's own advance() clock.
 */
PAGX_PIXEL_TEST(PAGXRuntimeTest, AnimationTimelineEvaluationOffset) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto innerComp = doc->makeNode<pagx::Composition>("inner");
  innerComp->width = 100;
  innerComp->height = 100;

  auto childLayer = doc->makeNode<pagx::Layer>("child-layer");
  childLayer->width = 100;
  childLayer->height = 100;
  innerComp->layers.push_back(childLayer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  childLayer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  childLayer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("shift");
  anim->duration = 20;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Once;
  innerComp->animations.push_back(anim);

  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "color";
  anim->objects.push_back(obj);

  auto* colorProp = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorProp->name = "color";
  pagx::Color green{0, 1, 0, 1, pagx::ColorSpace::SRGB};
  pagx::Color red{1, 0, 0, 1, pagx::ColorSpace::SRGB};
  colorProp->keyframes.push_back({0, green, pagx::KeyframeInterpolationType::Hold, {}, {}});
  colorProp->keyframes.push_back({10, red, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(colorProp);

  auto rootLayer = doc->makeNode<pagx::Layer>("slot");
  rootLayer->width = 100;
  rootLayer->height = 100;
  rootLayer->composition = innerComp;

  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "shift";
  driver->evaluationOffset = 5;
  rootLayer->timelines.push_back(std::move(driver));

  doc->layers.push_back(rootLayer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);

  // At frame 10 (167ms), evalFrame = max(0, 10-5) = 5, still in the green (frame 0) Hold.
  // Without the offset, frame 10 would already be at the red (frame 10) keyframe.
  scene->advanceAndApply(167000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(
      Baseline::Compare(surface, "PAGXRuntimeTest/AnimationTimelineEvaluationOffset_green"));

  // At frame 15 (250ms), evalFrame = max(0, 15-5) = 10, reaching the red keyframe.
  scene->advanceAndApply(83000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AnimationTimelineEvaluationOffset_red"));
}

/**
 * Test case: a negative AnimationTimeline.evaluationOffset skips the animation ahead so its
 * content starts partway in, matching PAG's signed compositionStartTime (negative = trim from the
 * front). The animation is green at frame 0 and red at frame 10 (Hold). With
 * evaluationOffset = -10, the evaluation frame is currentFrame + 10, so even at timeline
 * frame 0 the content is already at the red keyframe.
 */
PAGX_PIXEL_TEST(PAGXRuntimeTest, AnimationTimelineNegativeEvaluationOffset) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto innerComp = doc->makeNode<pagx::Composition>("inner");
  innerComp->width = 100;
  innerComp->height = 100;

  auto childLayer = doc->makeNode<pagx::Layer>("child-layer");
  childLayer->width = 100;
  childLayer->height = 100;
  innerComp->layers.push_back(childLayer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  childLayer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  childLayer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("shift");
  anim->duration = 20;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Once;
  innerComp->animations.push_back(anim);

  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "color";
  anim->objects.push_back(obj);

  auto* colorProp = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorProp->name = "color";
  pagx::Color green{0, 1, 0, 1, pagx::ColorSpace::SRGB};
  pagx::Color red{1, 0, 0, 1, pagx::ColorSpace::SRGB};
  colorProp->keyframes.push_back({0, green, pagx::KeyframeInterpolationType::Hold, {}, {}});
  colorProp->keyframes.push_back({10, red, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(colorProp);

  auto rootLayer = doc->makeNode<pagx::Layer>("slot");
  rootLayer->width = 100;
  rootLayer->height = 100;
  rootLayer->composition = innerComp;

  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "shift";
  driver->evaluationOffset = -10;
  rootLayer->timelines.push_back(std::move(driver));

  doc->layers.push_back(rootLayer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);

  // At frame 2 (33ms), evalFrame = max(0, 2-(-10)) = 12, already past the red (frame 10) keyframe.
  // Without the negative offset, frame 2 would still be green. The skip-ahead lands on red.
  scene->advanceAndApply(33000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(
      Baseline::Compare(surface, "PAGXRuntimeTest/AnimationTimelineNegativeEvaluationOffset_red"));
}

/**
 * Test case: visibility driven by a "visible" bool channel with Hold keyframes (0, false) ->
 * (30, true) -> (60, false). The target fills the frame red, so the three sampled instants
 * distinguish before-window (hidden), inside-window (visible red), and after-window (hidden).
 */
PAGX_PIXEL_TEST(PAGXRuntimeTest, AnimationVisibleChannelWindow) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto innerComp = doc->makeNode<pagx::Composition>("inner");
  innerComp->width = 100;
  innerComp->height = 100;

  auto childLayer = doc->makeNode<pagx::Layer>("color");
  childLayer->width = 100;
  childLayer->height = 100;
  innerComp->layers.push_back(childLayer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  childLayer->contents.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  childLayer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("window");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Once;
  innerComp->animations.push_back(anim);

  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "color";
  anim->objects.push_back(obj);

  auto* visibleProp = doc->makeNode<pagx::TypedChannel<bool>>();
  visibleProp->name = "visible";
  visibleProp->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  visibleProp->keyframes.push_back({30, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  visibleProp->keyframes.push_back({60, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(visibleProp);

  auto rootLayer = doc->makeNode<pagx::Layer>("slot");
  rootLayer->width = 100;
  rootLayer->height = 100;
  rootLayer->composition = innerComp;

  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "window";
  rootLayer->timelines.push_back(std::move(driver));

  doc->layers.push_back(rootLayer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);

  // At 0.25s the animation clock is before the window start (frame 30 = 0.5s): the target is hidden.
  scene->advanceAndApply(250000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AnimationVisibleChannelWindow_hidden"));

  // At 0.75s the clock is inside [0.5s, 1.0s): the target is visible (red).
  scene->advanceAndApply(500000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AnimationVisibleChannelWindow_visible"));

  // At 1.25s the clock is past the window end (frame 60 = 1.0s): the target is hidden again.
  scene->advanceAndApply(500000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXRuntimeTest/AnimationVisibleChannelWindow_hidden"));
}

static bool ReadSurfacePixels(const std::shared_ptr<pagx::PAGSurface>& surface,
                              std::vector<uint8_t>* pixels) {
  tgfx::Bitmap bitmap(surface->width(), surface->height(), false, false);
  tgfx::Pixmap pixmap(bitmap);
  if (pixmap.isEmpty() || !surface->readPixels(pixmap.writablePixels(), pixmap.rowBytes())) {
    return false;
  }
  auto* bytes = static_cast<uint8_t*>(pixmap.writablePixels());
  pixels->assign(bytes, bytes + pixmap.rowBytes() * pixmap.height());
  return true;
}

// Builds a 100x100 document whose default output view is a 20x20 window over a red square, so a
// target-view render shows red in the top-left corner and nothing elsewhere.
static std::shared_ptr<pagx::PAGXDocument> MakeTargetViewDocument() {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("target");
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {10, 10};
  rect->position = {25, 25};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);
  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);
  return doc;
}

// Finds the public layer handle by source node, independent of runtime helper layers.
static std::shared_ptr<pagx::PAGLayer> LayerHandleFor(pagx::PAGScene* scene,
                                                      const pagx::Layer* node) {
  if (scene == nullptr || node == nullptr) {
    return nullptr;
  }
  std::vector<std::shared_ptr<pagx::PAGLayer>> pending = {scene->rootComposition()};
  while (!pending.empty()) {
    auto layer = pending.back();
    pending.pop_back();
    if (layer == nullptr) {
      continue;
    }
    if (layer->getNode() == node) {
      return layer;
    }
    const auto& children = layer->getChildren();
    pending.insert(pending.end(), children.begin(), children.end());
  }
  return nullptr;
}

// Adds a layer whose only content is a 10x10 opaque rect centered at root (25,25), so the layer
// covers the same point as MakeTargetViewDocument() does.
static pagx::Layer* AddCenteredRectLayer(pagx::PAGXDocument* doc, const std::string& id) {
  auto* layer = doc->makeNode<pagx::Layer>(id);
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {10, 10};
  rect->position = {25, 25};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, fill};
  return layer;
}

static bool ContainsLayer(const std::vector<std::shared_ptr<pagx::PAGLayer>>& layers,
                          const std::shared_ptr<pagx::PAGLayer>& layer) {
  return std::find(layers.begin(), layers.end(), layer) != layers.end();
}

/**
 * Test case: drawing a target-layer view repeatedly to the same surface must produce identical
 * frames. A PAGSurface keeps one Canvas for its lifetime, so the view transform applied by
 * PAGScene::draw() has to be scoped to the draw; otherwise every frame accumulates the translate /
 * scale and the content eventually leaves the output window.
 */
PAGX_TEST(PAGXRuntimeTest, RepeatedTargetViewDrawKeepsCanvasState) {
  auto doc = MakeTargetViewDocument();

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_TRUE(surface != nullptr);

  std::vector<uint8_t> firstFrame = {};
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  ASSERT_TRUE(ReadSurfacePixels(surface, &firstFrame));
  EXPECT_EQ(firstFrame[3], 255u);

  std::vector<uint8_t> secondFrame = {};
  ASSERT_TRUE(scene->draw(surface));
  ASSERT_TRUE(ReadSurfacePixels(surface, &secondFrame));
  EXPECT_EQ(secondFrame, firstFrame);
  EXPECT_FALSE(scene->hasContentChanged());
}

PAGX_TEST(PAGXRuntimeTest, TargetViewClearedBoundsWithoutNotifyFailsDraw) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));

  doc->outputBounds.reset();
  auto info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::Invalid);
  EXPECT_FALSE(info.bounds.has_value());
  EXPECT_NE(info.error.find("outputBounds"), std::string::npos);
  EXPECT_FALSE(scene->getOutputBounds().has_value());
  EXPECT_FALSE(scene->draw(surface));

  doc->clearOutputView();
  info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::None);
  EXPECT_FALSE(info.bounds.has_value());
  EXPECT_TRUE(info.error.empty());
  EXPECT_TRUE(scene->draw(surface));
}

/**
 * Test case: setOutputView() updates the declaration of a live scene without a separate
 * notifyChange(). The snapshot, draw target, hit testing and redraw flag all follow the new
 * declaration, and an invalid declaration fails safely until the view is set again or cleared.
 */
PAGX_TEST(PAGXRuntimeTest, OutputViewSetterUpdatesLiveScene) {
  auto doc = MakeTargetViewDocument();
  doc->clearOutputView();
  auto* otherLayer = AddCenteredRectLayer(doc.get(), "other");
  ASSERT_NE(otherLayer, nullptr);
  doc->layers.push_back(otherLayer);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto root = scene->rootComposition();
  auto surface = pagx::PAGSurface::MakeOffscreen(40, 40);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  std::vector<uint8_t> wholeCanvasPixels = {};
  ASSERT_TRUE(ReadSurfacePixels(surface, &wholeCanvasPixels));

  doc->setOutputView("other", pagx::Rect::MakeXYWH(20, 20, 40, 40));
  EXPECT_EQ(scene->rootComposition(), root);
  auto info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::Valid);
  ASSERT_TRUE(info.bounds.has_value());
  EXPECT_EQ(info.bounds->width, 40.0f);
  EXPECT_TRUE(scene->hasContentChanged());

  auto* otherNode = doc->findNode<pagx::Layer>("other");
  ASSERT_NE(otherNode, nullptr);
  auto other = LayerHandleFor(scene.get(), otherNode);
  ASSERT_NE(other, nullptr);
  auto target = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("target"));
  ASSERT_NE(target, nullptr);
  auto hits = scene->getLayersUnderPoint(5, 5);
  EXPECT_TRUE(ContainsLayer(hits, other));
  EXPECT_FALSE(ContainsLayer(hits, target));

  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  std::vector<uint8_t> pixels = {};
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  auto offset = (5 * surface->width() + 5) * 4;
  EXPECT_EQ(pixels[offset], 255u);
  EXPECT_EQ(pixels[offset + 1], 255u);
  EXPECT_EQ(pixels[offset + 2], 255u);
  EXPECT_EQ(pixels[offset + 3], 255u);

  doc->setOutputView("missing", pagx::Rect::MakeXYWH(20, 20, 40, 40));
  info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::Invalid);
  EXPECT_FALSE(info.error.empty());
  EXPECT_FALSE(scene->getOutputBounds().has_value());
  EXPECT_FALSE(scene->draw(surface));

  doc->setOutputView("target", pagx::Rect::MakeXYWH(20, 20, 40, 40));
  info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::Valid);
  EXPECT_TRUE(scene->draw(surface));

  doc->clearOutputView();
  info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::None);
  EXPECT_FALSE(info.bounds.has_value());
  EXPECT_EQ(scene->rootComposition(), root);
  EXPECT_TRUE(scene->hasContentChanged());
  EXPECT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  EXPECT_EQ(pixels, wholeCanvasPixels);
}

PAGX_TEST(PAGXRuntimeTest, ClearingInvalidOutputViewSchedulesFullCanvasDraw) {
  auto doc = MakeTargetViewDocument();
  doc->clearOutputView();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(40, 40);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());

  doc->setOutputView("missing", pagx::Rect::MakeXYWH(20, 20, 20, 20));
  EXPECT_FALSE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());

  doc->targetLayerId.clear();
  doc->outputBounds.reset();
  doc->clearOutputView();
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::None);
  EXPECT_TRUE(scene->hasContentChanged());
  EXPECT_FALSE(scene->draw(nullptr));
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
}

PAGX_TEST(PAGXRuntimeTest, OutputViewEditsPreserveEmbeddingSceneState) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->compositionFilePath = "external.pagx";
  doc->layers.push_back(host);
  auto* schema = doc->makeNode<pagx::ViewModel>("root");
  auto* counter = doc->makeNode<pagx::ViewModelProperty>();
  counter->name = "counter";
  counter->propertyType = pagx::ViewModelPropertyType::Number;
  counter->defaultNumber = 7;
  schema->properties.push_back(counter);
  doc->viewModel = schema;

  const std::string xml = "<pagx width=\"20\" height=\"20\"><Layer id=\"target\"/></pagx>";
  auto data = pagx::Data::MakeWithCopy(xml.data(), xml.size());
  ASSERT_TRUE(doc->loadFileData("external.pagx", data));
  auto child = host->externalDoc;
  ASSERT_NE(child, nullptr);
  auto parentScene = pagx::PAGScene::Make(doc);
  auto firstChildScene = pagx::PAGScene::Make(child);
  auto secondChildScene = pagx::PAGScene::Make(child);
  ASSERT_NE(parentScene, nullptr);
  ASSERT_NE(firstChildScene, nullptr);
  ASSERT_NE(secondChildScene, nullptr);
  auto parentRoot = parentScene->rootComposition();
  auto viewModel = parentScene->viewModel();
  ASSERT_NE(viewModel, nullptr);
  auto value = viewModel->propertyNumber("counter");
  ASSERT_NE(value, nullptr);
  value->value(42);

  const auto bounds = pagx::Rect::MakeXYWH(0, 0, 10, 10);
  child->setOutputView("target", bounds);
  EXPECT_EQ(parentScene->rootComposition(), parentRoot);
  ASSERT_EQ(parentScene->viewModel(), viewModel);
  EXPECT_EQ(value->value(), 42);
  EXPECT_EQ(parentScene->getOutputViewInfo().status, pagx::OutputViewStatus::None);
  EXPECT_EQ(firstChildScene->getOutputBounds(), bounds);
  EXPECT_EQ(secondChildScene->getOutputBounds(), bounds);

  child->clearOutputView();
  EXPECT_EQ(parentScene->rootComposition(), parentRoot);
  EXPECT_EQ(parentScene->viewModel(), viewModel);
  EXPECT_EQ(firstChildScene->getOutputViewInfo().status, pagx::OutputViewStatus::None);
  EXPECT_EQ(secondChildScene->getOutputViewInfo().status, pagx::OutputViewStatus::None);
}

/**
 * Test case: surface-space queries must apply the same output-window shift as draw(), and hit
 * testing must follow the same transform. The red square is centered at root (25,25) and covers
 * (20,20)-(30,30); with an output window starting at (20,20) it appears at (0,0)-(10,10) on the
 * surface.
 */
PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestOriginAndDisplayTransform) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Valid);
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto target = LayerHandleFor(scene.get(), targetNode);
  ASSERT_NE(target, nullptr);

  auto bounds = scene->getGlobalBounds(target);
  EXPECT_FLOAT_EQ(bounds.x, 0);
  EXPECT_FLOAT_EQ(bounds.y, 0);
  EXPECT_FLOAT_EQ(bounds.width, 10);
  EXPECT_FLOAT_EQ(bounds.height, 10);
  EXPECT_TRUE(target->hitTestPoint(5, 5));
  EXPECT_FALSE(target->hitTestPoint(15, 15));
  auto identityHits = scene->getLayersUnderPoint(5, 5);
  ASSERT_EQ(identityHits.size(), 1u);
  EXPECT_EQ(identityHits[0], target);
  // Local (20,20) maps to surface (0,0), so the root-to-surface matrix translates by -20.
  auto matrix = target->getGlobalMatrix();
  EXPECT_FLOAT_EQ(matrix.tx, -20);
  EXPECT_FLOAT_EQ(matrix.ty, -20);

  // The output-window shift composes with the display zoom and content offset exactly like draw().
  auto* options = scene->getDisplayOptions();
  options->setZoomScale(2);
  options->setContentOffset(10, 5);
  auto zoomed = scene->getGlobalBounds(target);
  EXPECT_FLOAT_EQ(zoomed.x, 10);
  EXPECT_FLOAT_EQ(zoomed.y, 5);
  EXPECT_FLOAT_EQ(zoomed.width, 20);
  EXPECT_FLOAT_EQ(zoomed.height, 20);
  EXPECT_TRUE(target->hitTestPoint(10, 5));
  EXPECT_FALSE(target->hitTestPoint(0, 0));
  auto zoomedHits = scene->getLayersUnderPoint(10, 5);
  ASSERT_EQ(zoomedHits.size(), 1u);
  EXPECT_EQ(zoomedHits[0], target);
  EXPECT_TRUE(scene->getLayersUnderPoint(0, 0).empty());
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestRestrictsSubtree) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* outer = doc->makeNode<pagx::Layer>("outer");
  outer->width = 100;
  outer->height = 100;
  doc->layers.push_back(outer);
  auto* target = doc->makeNode<pagx::Layer>("target");
  target->width = 100;
  target->height = 100;
  outer->children.push_back(target);
  outer->children.push_back(AddCenteredRectLayer(doc.get(), "sibling"));
  target->children.push_back(AddCenteredRectLayer(doc.get(), "bottom"));
  target->children.push_back(AddCenteredRectLayer(doc.get(), "top"));
  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto top = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("top"));
  auto bottom = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("bottom"));
  auto targetHandle = LayerHandleFor(scene.get(), target);
  auto sibling = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("sibling"));
  auto outerHandle = LayerHandleFor(scene.get(), outer);
  auto root = scene->rootComposition();
  ASSERT_NE(top, nullptr);
  ASSERT_NE(bottom, nullptr);
  ASSERT_NE(targetHandle, nullptr);
  ASSERT_NE(sibling, nullptr);
  ASSERT_NE(outerHandle, nullptr);
  ASSERT_NE(root, nullptr);

  auto hits = scene->getLayersUnderPoint(5, 5);
  ASSERT_EQ(hits.size(), 3u);
  EXPECT_EQ(hits[0], top);
  EXPECT_EQ(hits[1], bottom);
  EXPECT_EQ(hits[2], targetHandle);
  EXPECT_FALSE(ContainsLayer(hits, sibling));
  EXPECT_FALSE(ContainsLayer(hits, outerHandle));

  EXPECT_TRUE(top->hitTestPoint(5, 5));
  EXPECT_TRUE(targetHandle->hitTestPoint(5, 5));
  // Layers the target view does not render are unreachable through either API.
  EXPECT_FALSE(sibling->hitTestPoint(5, 5));
  EXPECT_FALSE(outerHandle->hitTestPoint(5, 5));
  EXPECT_FALSE(root->hitTestPoint(5, 5));
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestClipsOutputBounds) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* target = doc->makeNode<pagx::Layer>("target");
  target->width = 100;
  target->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  // The geometry covers the whole canvas, so only the output window can reject a point.
  rect->size = {200, 200};
  rect->position = {50, 50};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  target->contents = {rect, fill};
  doc->layers.push_back(target);
  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);

  EXPECT_TRUE(targetHandle->hitTestPoint(0, 0));
  EXPECT_TRUE(targetHandle->hitTestPoint(19.5f, 19.5f));
  ASSERT_EQ(scene->getLayersUnderPoint(0, 0).size(), 1u);
  // The window bounds are top-left inclusive and bottom-right exclusive.
  EXPECT_FALSE(targetHandle->hitTestPoint(-0.5f, 5));
  EXPECT_FALSE(targetHandle->hitTestPoint(5, -0.5f));
  EXPECT_FALSE(targetHandle->hitTestPoint(20, 5));
  EXPECT_FALSE(targetHandle->hitTestPoint(5, 20));
  EXPECT_TRUE(scene->getLayersUnderPoint(-0.5f, 5).empty());
  EXPECT_TRUE(scene->getLayersUnderPoint(20, 5).empty());

  auto* options = scene->getDisplayOptions();
  options->setZoomScale(2);
  options->setContentOffset(10, 6);
  EXPECT_TRUE(targetHandle->hitTestPoint(20, 16));
  EXPECT_FALSE(targetHandle->hitTestPoint(9.5f, 16));
  EXPECT_FALSE(targetHandle->hitTestPoint(50, 16));
  EXPECT_FALSE(targetHandle->hitTestPoint(20, 5.5f));
  EXPECT_FALSE(targetHandle->hitTestPoint(20, 46));
  ASSERT_EQ(scene->getLayersUnderPoint(20, 16).size(), 1u);
  EXPECT_TRUE(scene->getLayersUnderPoint(50, 16).empty());
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestRejectsInvalidView) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto target = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("target"));
  ASSERT_NE(target, nullptr);

  // An incomplete declaration makes draw() and both hit test entry points reject the scene.
  doc->targetLayerId.clear();
  doc->notifyChange({doc.get()}, true);
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Invalid);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  target = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("target"));
  ASSERT_NE(target, nullptr);
  EXPECT_FALSE(target->hitTestPoint(5, 5));

  doc->targetLayerId = "target";
  doc->notifyChange({doc.get()}, true);
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Valid);
  target = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("target"));
  ASSERT_NE(target, nullptr);
  EXPECT_TRUE(target->hitTestPoint(5, 5));

  // Clearing the public bounds field without notifyChange() leaves the cached state Valid.
  doc->outputBounds = std::nullopt;
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  EXPECT_FALSE(target->hitTestPoint(5, 5));

  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);
  doc->notifyChange({doc.get()}, true);
  target = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("target"));
  ASSERT_NE(target, nullptr);
  scene->getDisplayOptions()->setZoomScale(0);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  EXPECT_FALSE(target->hitTestPoint(5, 5));
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestAppliesLayerConstraints) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* target = doc->makeNode<pagx::Layer>("target");
  target->width = 100;
  target->height = 100;
  doc->layers.push_back(target);
  auto* inner = AddCenteredRectLayer(doc.get(), "inner");
  target->children.push_back(inner);
  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto targetHandle = LayerHandleFor(scene.get(), target);
  auto innerHandle = LayerHandleFor(scene.get(), inner);
  ASSERT_NE(targetHandle, nullptr);
  ASSERT_NE(innerHandle, nullptr);
  EXPECT_TRUE(innerHandle->hitTestPoint(5, 5));

  inner->visible = false;
  doc->notifyChange({doc.get()}, true);
  innerHandle = LayerHandleFor(scene.get(), inner);
  ASSERT_NE(innerHandle, nullptr);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  EXPECT_FALSE(innerHandle->hitTestPoint(5, 5));
  inner->visible = true;

  target->visible = false;
  doc->notifyChange({doc.get()}, true);
  targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  EXPECT_FALSE(targetHandle->hitTestPoint(5, 5));
  target->visible = true;
  doc->notifyChange({doc.get()}, true);

  auto* mask = AddCenteredRectLayer(doc.get(), "mask");
  mask->visible = false;
  mask->x = 40;
  mask->y = 40;
  doc->layers.push_back(mask);
  inner->mask = mask;
  inner->maskType = pagx::MaskType::Alpha;
  doc->notifyChange({doc.get()}, true);
  innerHandle = LayerHandleFor(scene.get(), inner);
  ASSERT_NE(innerHandle, nullptr);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  EXPECT_FALSE(innerHandle->hitTestPoint(5, 5));
  mask->x = 0;
  mask->y = 0;
  doc->notifyChange({doc.get()}, true);

  inner->scrollRect = pagx::Rect::MakeXYWH(30, 30, 10, 10);
  inner->hasScrollRect = true;
  doc->notifyChange({doc.get()}, true);
  innerHandle = LayerHandleFor(scene.get(), inner);
  ASSERT_NE(innerHandle, nullptr);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
  EXPECT_FALSE(innerHandle->hitTestPoint(5, 5));
  inner->scrollRect = pagx::Rect::MakeXYWH(0, 0, 30, 30);

  doc->notifyChange({doc.get()}, true);
  innerHandle = LayerHandleFor(scene.get(), inner);
  ASSERT_NE(innerHandle, nullptr);
  ASSERT_EQ(scene->getLayersUnderPoint(5, 5).size(), 2u);
  EXPECT_TRUE(innerHandle->hitTestPoint(5, 5));
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestIgnoresOuterConstraints) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* outer = doc->makeNode<pagx::Layer>("outer");
  outer->width = 100;
  outer->height = 100;
  doc->layers.push_back(outer);
  auto* target = AddCenteredRectLayer(doc.get(), "target");
  outer->children.push_back(target);
  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);

  // An ancestor that the target view does not render must not reject a hit inside the target.
  outer->visible = false;
  doc->notifyChange({outer}, false);
  targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);
  EXPECT_TRUE(targetHandle->hitTestPoint(5, 5));
  ASSERT_EQ(scene->getLayersUnderPoint(5, 5).size(), 1u);

  // scrollRect also translates the subtree, so the content moves to (15,15)-(25,25) and root
  // (20,20), the top-left corner of the output window, still lands on it. A scroll check applied
  // to the ancestor would reject (20,20) because its scrolled local point is (15,15).
  outer->visible = true;
  outer->scrollRect = pagx::Rect::MakeXYWH(5, 5, 10, 10);
  outer->hasScrollRect = true;
  doc->notifyChange({doc.get()}, true);
  targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);
  EXPECT_TRUE(targetHandle->hitTestPoint(0, 0));
  ASSERT_EQ(scene->getLayersUnderPoint(0, 0).size(), 1u);

  // An ancestor still contributes its transform: shifting the target by (10,10) moves the hit.
  outer->scrollRect = {};
  outer->hasScrollRect = false;
  outer->x = 10;
  outer->y = 10;
  doc->notifyChange({outer}, false);
  targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);
  EXPECT_TRUE(targetHandle->hitTestPoint(15, 15));
  EXPECT_FALSE(targetHandle->hitTestPoint(5, 5));
  ASSERT_EQ(scene->getLayersUnderPoint(15, 15).size(), 1u);
  EXPECT_TRUE(scene->getLayersUnderPoint(5, 5).empty());
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestAllowsMaskTarget) {
  auto doc = MakeTargetViewDocument();
  auto* target = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(target, nullptr);
  auto* masked = doc->makeNode<pagx::Layer>("masked");
  masked->width = 100;
  masked->height = 100;
  masked->mask = target;
  masked->maskType = pagx::MaskType::Alpha;
  doc->layers.push_back(masked);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto targetHandle = LayerHandleFor(scene.get(), target);
  auto maskedHandle = LayerHandleFor(scene.get(), masked);
  ASSERT_NE(targetHandle, nullptr);
  ASSERT_NE(maskedHandle, nullptr);

  EXPECT_TRUE(targetHandle->hitTestPoint(5, 5));
  ASSERT_EQ(scene->getLayersUnderPoint(5, 5).size(), 1u);
  // Querying must not reparent the target or detach it from its mask owner.
  EXPECT_EQ(masked->mask, target);
  EXPECT_FALSE(maskedHandle->hitTestPoint(5, 5));
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestPreservesQueryState) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto targetHandle = LayerHandleFor(scene.get(), doc->findNode<pagx::Layer>("target"));
  ASSERT_NE(targetHandle, nullptr);

  auto before = scene->getLayersUnderPoint(5, 5);
  ASSERT_EQ(before.size(), 1u);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());

  auto after = scene->getLayersUnderPoint(5, 5);
  ASSERT_EQ(after.size(), before.size());
  EXPECT_EQ(after[0], before[0]);
  EXPECT_TRUE(targetHandle->hitTestPoint(5, 5));
  EXPECT_FALSE(scene->hasContentChanged());
}

PAGX_TEST(PAGXRuntimeTest, TargetViewHitTestShapePrecision) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* target = doc->makeNode<pagx::Layer>("target");
  target->width = 100;
  target->height = 100;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  ellipse->position = {25, 25};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  target->contents = {ellipse, fill};
  doc->layers.push_back(target);
  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(0, 0, 50, 50);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto targetHandle = LayerHandleFor(scene.get(), target);
  ASSERT_NE(targetHandle, nullptr);

  // (16,16) lies inside the 20x20 ellipse bounds but outside the circle itself.
  EXPECT_TRUE(targetHandle->hitTestPoint(16, 16, false));
  EXPECT_FALSE(targetHandle->hitTestPoint(16, 16, true));
  ASSERT_EQ(scene->getLayersUnderPoint(16, 16).size(), 1u);
}

/**
 * Test case: a target that another layer references as its mask must still be drawn. TGFX skips
 * child layers owned as masks, which used to drop the whole output when the target was such a mask.
 */
PAGX_TEST(PAGXRuntimeTest, TargetViewDrawsTargetReferencedAsMask) {
  auto doc = MakeTargetViewDocument();
  auto* target = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(target, nullptr);
  auto* masked = doc->makeNode<pagx::Layer>("masked");
  masked->width = 100;
  masked->height = 100;
  masked->mask = target;
  doc->layers.push_back(masked);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> pixels = {};
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  EXPECT_EQ(pixels[3], 255u);
  // The source document relationship is never changed by runtime parenting.
  EXPECT_EQ(masked->mask, target);
}

PAGX_TEST(PAGXRuntimeTest, TargetViewMaskOwnershipKeepsBoundsStable) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,100,100\">"
      "<Layer id=\"outer\"><Layer id=\"target\"><Rectangle position=\"25,25\" size=\"10,10\"/>"
      "<Fill color=\"#FF0000\"/></Layer></Layer>"
      "<Layer id=\"owner\" mask=\"@target\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#0000FF\"/></Layer></pagx>");
  ASSERT_NE(doc, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  auto otherScene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  ASSERT_NE(otherScene, nullptr);
  auto root = scene->rootComposition();
  auto outer = root->getChildren()[0];
  auto owner = root->getChildren()[1];
  auto target = outer->getChildren()[0];
  auto rootBounds = root->getBounds();
  auto outerBounds = outer->getBounds();
  auto ownerBounds = owner->getBounds();
  auto targetBounds = target->getBounds();
  auto otherBounds = otherScene->rootComposition()->getBounds();
  EXPECT_EQ(rootBounds, pagx::Rect::MakeXYWH(20, 20, 10, 10));
  EXPECT_TRUE(outerBounds.isEmpty());
#ifdef PAG_TEST_ACCESS_PRIVATE
  auto runtimeTarget = target->runtimeLayer;
  auto* originalParent = runtimeTarget->parent();
  ASSERT_EQ(owner->runtimeLayer->mask(), runtimeTarget);
#endif
  auto surface = pagx::PAGSurface::MakeOffscreen(200, 200);
  ASSERT_NE(surface, nullptr);
  for (int scale = 1; scale <= 3; scale++) {
    scene->getDisplayOptions()->setZoomScale(static_cast<float>(scale));
    scene->getDisplayOptions()->setContentOffset(10, 5);
    auto globalRoot = scene->getGlobalBounds(root);
    auto globalOuter = scene->getGlobalBounds(outer);
    auto globalOwner = scene->getGlobalBounds(owner);
    auto globalTarget = scene->getGlobalBounds(target);
    ASSERT_TRUE(scene->draw(surface));
    EXPECT_FALSE(scene->hasContentChanged());
    EXPECT_EQ(root->getBounds(), rootBounds);
    EXPECT_EQ(outer->getBounds(), outerBounds);
    EXPECT_EQ(owner->getBounds(), ownerBounds);
    EXPECT_EQ(target->getBounds(), targetBounds);
    EXPECT_EQ(scene->getGlobalBounds(root), globalRoot);
    EXPECT_EQ(scene->getGlobalBounds(outer), globalOuter);
    EXPECT_EQ(scene->getGlobalBounds(owner), globalOwner);
    EXPECT_EQ(scene->getGlobalBounds(target), globalTarget);
#ifdef PAG_TEST_ACCESS_PRIVATE
    EXPECT_EQ(runtimeTarget->parent(), originalParent);
    EXPECT_EQ(owner->runtimeLayer->mask(), runtimeTarget);
#endif
    EXPECT_EQ(otherScene->rootComposition()->getBounds(), otherBounds);
  }
  doc->clearOutputView();
  // clearOutputView() notifies live scenes itself.
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::None);
  EXPECT_EQ(scene->rootComposition()->getBounds(), rootBounds);
}

PAGX_TEST(PAGXRuntimeTest, OutputViewEditsInvalidateRenderedContent) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());

  auto* target = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(target, nullptr);
  target->alpha = 0;
  doc->notifyChange({target}, false);
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  std::vector<uint8_t> pixels = {};
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  EXPECT_EQ(pixels[3], 0u);

  doc->outputBounds = pagx::Rect::MakeXYWH(10, 10, 20, 20);
  doc->notifyChange({doc.get()}, false);
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
}

PAGX_TEST(PAGXRuntimeTest, OutputViewDisplayChangesInvalidateRenderedContent) {
  auto scene = pagx::PAGScene::Make(MakeTargetViewDocument());
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  auto* options = scene->getDisplayOptions();

  options->setZoomScale(2);
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  options->setZoomScale(2);
  EXPECT_FALSE(scene->hasContentChanged());

  options->setContentOffset(5, 10);
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  options->setContentOffset(5, 10);
  EXPECT_FALSE(scene->hasContentChanged());

  options->setBackgroundColor({0, 0, 1, 1});
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  options->setBackgroundColor({0, 0, 1, 1});
  EXPECT_FALSE(scene->hasContentChanged());

  options->setZoomScale(1.5f);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  options->setZoomScalePrecision(1);
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  options->setZoomScalePrecision(1);
  EXPECT_FALSE(scene->hasContentChanged());

  for (auto zoom : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                    std::numeric_limits<float>::infinity()}) {
    options->setZoomScale(zoom);
    EXPECT_FLOAT_EQ(options->getZoomScale(), 0.0f);
    EXPECT_TRUE(scene->hasContentChanged());
    EXPECT_FALSE(scene->draw(surface));
    EXPECT_FALSE(scene->hasContentChanged());

    options->setZoomScale(1.0f);
    EXPECT_TRUE(scene->hasContentChanged());
    EXPECT_TRUE(scene->draw(surface));
    EXPECT_FALSE(scene->hasContentChanged());
  }
}

PAGX_TEST(PAGXRuntimeTest, OutputViewRecordConsumesContentChanges) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto device = Devices::MakeDefault();
  ASSERT_NE(device, nullptr);
  DeviceLockScope scope(device);
  ASSERT_TRUE(static_cast<bool>(scope));
  auto surface = tgfx::Surface::Make(scope.context(), 20, 20);
  ASSERT_NE(surface, nullptr);
  auto wrapped = pagx::MakeFrom(device, surface);
  ASSERT_NE(wrapped, nullptr);

  EXPECT_TRUE(scene->hasContentChanged());
  auto recording = pagx::Record(scope.context(), scene, wrapped);
  ASSERT_NE(recording, nullptr);
  scope.context()->submit(std::move(recording));
  EXPECT_FALSE(scene->hasContentChanged());
  scene->getDisplayOptions()->setContentOffset(5, 5);
  EXPECT_TRUE(scene->hasContentChanged());
  recording = pagx::Record(scope.context(), scene, wrapped);
  ASSERT_NE(recording, nullptr);
  scope.context()->submit(std::move(recording));
  EXPECT_FALSE(scene->hasContentChanged());
}

PAGX_TEST(PAGXRuntimeTest, OutputViewImageReplacementInvalidatesRenderedContent) {
  auto doc = MakeTargetViewDocument();
  auto* target = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(target, nullptr);
  auto* imageNode = doc->makeNode<pagx::Image>();
  imageNode->filePath = "target.png";
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = imageNode;
  // A magnified 1x1 image with linear Decal sampling blends with transparent border texels.
  // Clamp keeps this solid-color fixture opaque so the assertions isolate resource replacement.
  pattern->tileModeX = pagx::TileMode::Clamp;
  pattern->tileModeY = pagx::TileMode::Clamp;
  auto* fill = static_cast<pagx::Fill*>(target->contents.back());
  fill->color = pattern;
  const uint8_t red[] = {255, 0, 0, 255};
  const uint8_t blue[] = {0, 0, 255, 255};
  auto info =
      tgfx::ImageInfo::Make(1, 1, tgfx::ColorType::RGBA_8888, tgfx::AlphaType::Premultiplied);
  auto redImage =
      pagx::MakeFrom(tgfx::Image::MakeFrom(info, tgfx::Data::MakeWithCopy(red, sizeof(red))));
  auto blueImage =
      pagx::MakeFrom(tgfx::Image::MakeFrom(info, tgfx::Data::MakeWithCopy(blue, sizeof(blue))));
  ASSERT_NE(redImage, nullptr);
  ASSERT_NE(blueImage, nullptr);
  ASSERT_TRUE(doc->loadFileData("target.png", redImage));
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  std::vector<uint8_t> pixels = {};
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  auto sampleOffset = (5 * surface->width() + 5) * 4;
  EXPECT_EQ(pixels[sampleOffset], 255u);
  EXPECT_EQ(pixels[sampleOffset + 2], 0u);
  EXPECT_EQ(pixels[sampleOffset + 3], 255u);

#ifdef PAG_TEST_ACCESS_PRIVATE
  auto runsBeforeImage = scene->outputViewValidationRuns;
  auto reusesBeforeImage = scene->outputViewValidationReuses;
#endif
  ASSERT_TRUE(doc->loadFileData("target.png", blueImage));
  EXPECT_TRUE(scene->hasContentChanged());
#ifdef PAG_TEST_ACCESS_PRIVATE
  // An Image resource notification is a render-only leaf edit, so the declaration is not rescanned.
  EXPECT_EQ(scene->outputViewValidationRuns, runsBeforeImage);
  EXPECT_EQ(scene->outputViewValidationReuses, reusesBeforeImage + 1);
#endif
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  EXPECT_EQ(pixels[sampleOffset], 0u);
  EXPECT_EQ(pixels[sampleOffset + 2], 255u);
  EXPECT_EQ(pixels[sampleOffset + 3], 255u);
}

/**
 * Test case: an edit that breaks the target view declaration after the scene was built must make
 * draw() fail instead of silently switching to a whole-canvas render, consume the pending content
 * change, and report the invalid state. Clearing both fields returns the document to the
 * whole-canvas state so a host can recover without rebuilding the scene.
 */
PAGX_TEST(PAGXRuntimeTest, InvalidOutputViewAfterEditRejectsDraw) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));

  doc->targetLayerId.clear();
  doc->notifyChange({doc.get()}, true);
  auto info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::Invalid);
  EXPECT_FALSE(info.error.empty());
  EXPECT_FALSE(info.bounds.has_value());
  EXPECT_FALSE(scene->getOutputBounds().has_value());
  EXPECT_TRUE(scene->hasContentChanged());
  EXPECT_FALSE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());

  doc->outputBounds.reset();
  doc->notifyChange({doc.get()}, true);
  info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::None);
  EXPECT_TRUE(info.error.empty());
  EXPECT_FALSE(info.bounds.has_value());
  EXPECT_FALSE(scene->getOutputBounds().has_value());
  EXPECT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());

  doc->targetLayerId = "target";
  doc->outputBounds = pagx::Rect::MakeXYWH(20, 20, 20, 20);
  doc->notifyChange({doc.get()}, true);
  info = scene->getOutputViewInfo();
  EXPECT_EQ(info.status, pagx::OutputViewStatus::Valid);
  EXPECT_TRUE(info.error.empty());
  ASSERT_TRUE(info.bounds.has_value());
  EXPECT_EQ(info.bounds->width, 20.0f);
  ASSERT_TRUE(scene->getOutputBounds().has_value());
  EXPECT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
}

// Returns the SolidColor node backing MakeTargetViewDocument()'s fill.
static pagx::SolidColor* SolidColorOfTarget(pagx::Layer* targetNode) {
  if (targetNode == nullptr || targetNode->contents.size() < 2) {
    return nullptr;
  }
  auto* fill = static_cast<pagx::Fill*>(targetNode->contents.back());
  return fill != nullptr ? static_cast<pagx::SolidColor*>(fill->color) : nullptr;
}

/**
 * Test case: render-only leaf edits (color, roundness) reuse the last Valid output view validation
 * instead of rescanning the document and the authored layer tree, while the frame is still marked
 * dirty and redrawn with the new content.
 */
PAGX_TEST(PAGXRuntimeTest, OutputViewValidationReusesForRenderOnlyLeafEdits) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto* solid = SolidColorOfTarget(targetNode);
  ASSERT_NE(solid, nullptr);
  auto* rect = targetNode->contents.empty()
                   ? nullptr
                   : static_cast<pagx::Rectangle*>(targetNode->contents.front());
  ASSERT_NE(rect, nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
#ifdef PAG_TEST_ACCESS_PRIVATE
  // Make() resolves the declaration once; the initial tree build only captures the snapshot.
  EXPECT_EQ(scene->outputViewValidationRuns, 1u);
#endif
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
#ifdef PAG_TEST_ACCESS_PRIVATE
  auto runs = scene->outputViewValidationRuns;
  auto reuses = scene->outputViewValidationReuses;
#endif

  solid->color = {0.0f, 1.0f, 0.0f, 1.0f};
  doc->notifyChange({solid}, false);
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Valid);
#ifdef PAG_TEST_ACCESS_PRIVATE
  EXPECT_EQ(scene->outputViewValidationRuns, runs);
  EXPECT_EQ(scene->outputViewValidationReuses, reuses + 1);
#endif
  EXPECT_TRUE(scene->hasContentChanged());
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
  std::vector<uint8_t> pixels = {};
  ASSERT_TRUE(ReadSurfacePixels(surface, &pixels));
  auto offset = (5 * surface->width() + 5) * 4;
  EXPECT_EQ(pixels[offset], 0u);
  EXPECT_EQ(pixels[offset + 1], 255u);
  EXPECT_EQ(pixels[offset + 2], 0u);
  EXPECT_EQ(pixels[offset + 3], 255u);

  rect->roundness = 5;
  doc->notifyChange({rect}, false);
#ifdef PAG_TEST_ACCESS_PRIVATE
  EXPECT_EQ(scene->outputViewValidationRuns, runs);
  EXPECT_EQ(scene->outputViewValidationReuses, reuses + 2);
#endif
}

#ifdef PAG_TEST_ACCESS_PRIVATE
/**
 * Test case: edits that cannot be proven render-only fall back to the full resolver. A layout
 * change and an ambiguous Layer notification both take the full path.
 */
PAGX_TEST(PAGXRuntimeTest, OutputViewValidationFallsBackForLayoutAndLayerEdits) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto* solid = SolidColorOfTarget(targetNode);
  ASSERT_NE(solid, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
  auto runs = scene->outputViewValidationRuns;

  doc->notifyChange({solid}, true);
  EXPECT_EQ(scene->outputViewValidationRuns, runs + 1);

  runs = scene->outputViewValidationRuns;
  targetNode->alpha = 0.5f;
  doc->notifyChange({targetNode}, false);
  EXPECT_EQ(scene->outputViewValidationRuns, runs + 1);
}
#endif

/**
 * Test case: a render leaf that directly carries the target id must invalidate the declaration even
 * though the id index was not re-registered. Fixing the id restores the Valid state.
 */
PAGX_TEST(PAGXRuntimeTest, OutputViewValidationDetectsRenderLeafIdConflict) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto* solid = SolidColorOfTarget(targetNode);
  ASSERT_NE(solid, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
#ifdef PAG_TEST_ACCESS_PRIVATE
  auto runs = scene->outputViewValidationRuns;
#endif

  solid->id = "target";
  doc->notifyChange({solid}, false);
#ifdef PAG_TEST_ACCESS_PRIVATE
  EXPECT_EQ(scene->outputViewValidationRuns, runs + 1);
#endif
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Invalid);
  EXPECT_FALSE(scene->getOutputViewInfo().error.empty());

  solid->id.clear();
  doc->notifyChange({solid}, false);
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Valid);
  EXPECT_TRUE(scene->draw(surface));
}

/**
 * Test case: creating a node bumps the registry version and forces the full resolver even when the
 * new node has no owning Layer, so the collapsed dirty set is empty.
 */
PAGX_TEST(PAGXRuntimeTest, OutputViewValidationFallsBackForNewUnreferencedNode) {
  auto doc = MakeTargetViewDocument();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));
#ifdef PAG_TEST_ACCESS_PRIVATE
  auto runs = scene->outputViewValidationRuns;
#endif

  auto* orphan = doc->makeNode<pagx::SolidColor>();
  ASSERT_NE(orphan, nullptr);
  doc->notifyChange({orphan}, false);
  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::Valid);
#ifdef PAG_TEST_ACCESS_PRIVATE
  EXPECT_EQ(scene->outputViewValidationRuns, runs + 1);
#endif
  EXPECT_TRUE(scene->hasContentChanged());
}

#ifdef PAG_TEST_ACCESS_PRIVATE
/**
 * Test case: each scene owns its validation snapshot, so one scene reusing a result does not starve
 * another scene of the same notification.
 */
PAGX_TEST(PAGXRuntimeTest, OutputViewValidationIsPerScene) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto* solid = SolidColorOfTarget(targetNode);
  ASSERT_NE(solid, nullptr);
  auto sceneA = pagx::PAGScene::Make(doc);
  auto sceneB = pagx::PAGScene::Make(doc);
  ASSERT_NE(sceneA, nullptr);
  ASSERT_NE(sceneB, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(sceneA->draw(surface));
  ASSERT_TRUE(sceneB->draw(surface));
  auto reusesA = sceneA->outputViewValidationReuses;
  auto reusesB = sceneB->outputViewValidationReuses;

  solid->color = {0.0f, 0.0f, 1.0f, 1.0f};
  doc->notifyChange({solid}, false);
  EXPECT_EQ(sceneA->outputViewValidationReuses, reusesA + 1);
  EXPECT_EQ(sceneB->outputViewValidationReuses, reusesB + 1);
}

// Hands back the runtime tgfx layer bound to the authored target, plus its parent pointer in the
// runtime tree. Used to simulate a broken hookup without changing the authored declaration.
static std::shared_ptr<tgfx::Layer> RuntimeTargetOf(pagx::PAGScene* scene,
                                                    const pagx::Layer* targetNode,
                                                    tgfx::Layer** outParent) {
  auto composition = scene != nullptr ? scene->rootComposition() : nullptr;
  auto* binding = composition != nullptr ? composition->binding.get() : nullptr;
  if (binding == nullptr || targetNode == nullptr) {
    return nullptr;
  }
  auto runtimeLayer = binding->get<tgfx::Layer>(targetNode);
  if (outParent != nullptr) {
    *outParent = runtimeLayer != nullptr ? runtimeLayer->parent() : nullptr;
  }
  return runtimeLayer;
}

// A prepared wrapper must be reused across frames: the target keeps the same parent layer between
// draws, and the original tree is restored after an edit invalidates the state.
PAGX_TEST(PAGXRuntimeTest, TargetViewReusesPreparedWrapper) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);

  // Capture the untouched tree before drawing: the prepared state has not been created yet.
  tgfx::Layer* originalParent = nullptr;
  auto runtimeTarget = RuntimeTargetOf(scene.get(), targetNode, &originalParent);
  ASSERT_NE(runtimeTarget, nullptr);
  ASSERT_NE(originalParent, nullptr);

  ASSERT_TRUE(scene->draw(surface));
  auto* preparedParent = runtimeTarget->parent();
  ASSERT_NE(preparedParent, nullptr);
  ASSERT_NE(preparedParent, originalParent);

  // Repeating the draw reuses the same prepared wrapper instead of re-hooking the target.
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_EQ(runtimeTarget->parent(), preparedParent);

  // An edit invalidates the state and restores the target to its original parent. Re-fetch the
  // runtime layer because an in-place refresh may replace it.
  targetNode->alpha = 0.5f;
  doc->notifyChange({targetNode}, false);
  auto refreshedTarget = RuntimeTargetOf(scene.get(), targetNode, nullptr);
  ASSERT_NE(refreshedTarget, nullptr);
  EXPECT_EQ(refreshedTarget->parent(), originalParent);

  // The next draw prepares a fresh wrapper and still renders correctly.
  EXPECT_TRUE(scene->draw(surface));
}

// Detaching the runtime target before the first draw makes preparation fail. draw() must return
// false without consuming the pending redraw, and re-attaching it must let a later draw succeed.
PAGX_TEST(PAGXRuntimeTest, TargetViewDetachedBeforePrepareFailsDraw) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);

  tgfx::Layer* originalParent = nullptr;
  auto runtimeTarget = RuntimeTargetOf(scene.get(), targetNode, &originalParent);
  ASSERT_NE(runtimeTarget, nullptr);
  ASSERT_NE(originalParent, nullptr);
  runtimeTarget->removeFromParent();

  EXPECT_TRUE(scene->hasContentChanged());
  EXPECT_FALSE(scene->draw(surface));
  EXPECT_TRUE(scene->hasContentChanged());

  originalParent->addChild(runtimeTarget);
  EXPECT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
}

// Damaging the hookup after a successful preparation must fail without a silent re-hook, preserve
// the pending redraw, and make pagx::Record() fail the same way. Re-attaching into the prepared
// wrapper recovers the frame.
PAGX_TEST(PAGXRuntimeTest, TargetViewDamagedAfterPrepareFailsDrawAndRecord) {
  auto doc = MakeTargetViewDocument();
  auto* targetNode = doc->findNode<pagx::Layer>("target");
  ASSERT_NE(targetNode, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(20, 20);
  ASSERT_NE(surface, nullptr);

  ASSERT_TRUE(scene->draw(surface));
  auto runtimeTarget = RuntimeTargetOf(scene.get(), targetNode, nullptr);
  ASSERT_NE(runtimeTarget, nullptr);
  auto* wrapper = runtimeTarget->parent();
  ASSERT_NE(wrapper, nullptr);
  runtimeTarget->removeFromParent();
  scene->getDisplayOptions()->setContentOffset(1, 1);
  EXPECT_TRUE(scene->hasContentChanged());

  EXPECT_FALSE(scene->draw(surface));
  EXPECT_TRUE(scene->hasContentChanged());

  {
    auto device = Devices::MakeDefault();
    ASSERT_NE(device, nullptr);
    DeviceLockScope scope(device);
    ASSERT_TRUE(static_cast<bool>(scope));
    auto recordingSurface = tgfx::Surface::Make(scope.context(), 20, 20);
    ASSERT_NE(recordingSurface, nullptr);
    auto wrapped = pagx::MakeFrom(device, recordingSurface);
    ASSERT_NE(wrapped, nullptr);
    EXPECT_EQ(pagx::Record(scope.context(), scene, wrapped), nullptr);
    EXPECT_TRUE(scene->hasContentChanged());
  }

  wrapper->addChild(runtimeTarget);
  EXPECT_TRUE(scene->draw(surface));
  EXPECT_FALSE(scene->hasContentChanged());
}
#endif

// Helper that builds a scene owning a single Animation with the given loop mode. The animation is
// 60 frames at 60 fps so DurationMicros == 1_000_000 exactly, keeping the boundary math free of
// rounding noise (an integer-only period is required for the period-boundary assertions below).
// The scene is returned alongside the animation because PAGAnimation only holds a weak reference
// to its owning scene: without keeping the scene alive in the caller, duration()/playbackPeriod()
// short-circuit to 0 via the owner.expired() guard and every assertion below would fire.
struct AnimationFixture {
  std::shared_ptr<pagx::PAGScene> scene;
  std::shared_ptr<pagx::PAGAnimation> animation;
};
static AnimationFixture MakeAnimationFixture(pagx::LoopMode loop) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto anim = doc->makeNode<pagx::Animation>("main");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = loop;
  doc->animations.push_back(anim);
  AnimationFixture fixture;
  fixture.scene = pagx::PAGScene::Make(doc);
  if (fixture.scene != nullptr) {
    fixture.animation =
        std::static_pointer_cast<pagx::PAGAnimation>(fixture.scene->getAnimation("main"));
  }
  return fixture;
}

/**
 * Test case: playbackPeriod reports one full loop period per loop mode. Once/Loop expose the
 * animation duration; PingPong doubles it because a full loop is forward + back.
 */
PAGX_TEST(PAGXRuntimeTest, PlaybackPeriodByLoopMode) {
  auto once = MakeAnimationFixture(pagx::LoopMode::Once);
  ASSERT_TRUE(once.animation != nullptr);
  EXPECT_EQ(once.animation->duration(), 1'000'000);
  EXPECT_EQ(once.animation->playbackPeriod(), 1'000'000);

  auto loop = MakeAnimationFixture(pagx::LoopMode::Loop);
  ASSERT_TRUE(loop.animation != nullptr);
  EXPECT_EQ(loop.animation->playbackPeriod(), 1'000'000);

  auto pingPong = MakeAnimationFixture(pagx::LoopMode::PingPong);
  ASSERT_TRUE(pingPong.animation != nullptr);
  EXPECT_EQ(pingPong.animation->playbackPeriod(), 2'000'000);
}

/**
 * Test case: playbackPosition traces a monotonic timeline across one full loop period per mode.
 * The key invariant guarded here is the period-boundary special case: when elapsedUs is a positive
 * integer multiple of the period, playbackPosition reports period (not 0), so a seek-to-end lands
 * the progress bar on the right edge instead of snapping back to the start. Once clamps to the
 * period end so post-duration reads stay at duration.
 */
PAGX_TEST(PAGXRuntimeTest, PlaybackPositionBoundaries) {
  const int64_t D = 1'000'000;

  auto once = MakeAnimationFixture(pagx::LoopMode::Once);
  ASSERT_TRUE(once.animation != nullptr);
  once.animation->setCurrentTime(0);
  EXPECT_EQ(once.animation->playbackPosition(), 0);
  once.animation->setCurrentTime(D / 2);
  EXPECT_EQ(once.animation->playbackPosition(), D / 2);
  once.animation->setCurrentTime(D);
  EXPECT_EQ(once.animation->playbackPosition(), D);
  // Once clamps past-the-end reads to the period end rather than wrapping.
  once.animation->setCurrentTime(2 * D);
  EXPECT_EQ(once.animation->playbackPosition(), D);

  auto loop = MakeAnimationFixture(pagx::LoopMode::Loop);
  ASSERT_TRUE(loop.animation != nullptr);
  loop.animation->setCurrentTime(0);
  EXPECT_EQ(loop.animation->playbackPosition(), 0);
  loop.animation->setCurrentTime(D / 2);
  EXPECT_EQ(loop.animation->playbackPosition(), D / 2);
  // Period boundary: elapsedUs % period is 0 but the position reports period so the progress bar
  // stays at the far right. Also holds at any positive integer multiple.
  loop.animation->setCurrentTime(D);
  EXPECT_EQ(loop.animation->playbackPosition(), D);
  loop.animation->setCurrentTime(2 * D);
  EXPECT_EQ(loop.animation->playbackPosition(), D);

  auto pingPong = MakeAnimationFixture(pagx::LoopMode::PingPong);
  ASSERT_TRUE(pingPong.animation != nullptr);
  const int64_t P = 2 * D;
  pingPong.animation->setCurrentTime(0);
  EXPECT_EQ(pingPong.animation->playbackPosition(), 0);
  pingPong.animation->setCurrentTime(D);
  EXPECT_EQ(pingPong.animation->playbackPosition(), D);
  // PingPong period boundary (elapsedUs == 2 * duration): same invariant as Loop, position holds
  // at period instead of folding to 0.
  pingPong.animation->setCurrentTime(P);
  EXPECT_EQ(pingPong.animation->playbackPosition(), P);
  pingPong.animation->setCurrentTime(2 * P);
  EXPECT_EQ(pingPong.animation->playbackPosition(), P);
}

/**
 * Test case: seek-to-end progress reading vs. currentTime (the value apply() feeds into channel
 * evaluation). At a period boundary Loop/PingPong intentionally report a non-zero playbackPosition
 * for the progress bar while currentTime folds to 0, because "end of a period" and "start of the
 * next period" are the same instant on the timeline. This asserts the intended divergence so a
 * future edit that unifies the two ends up caught here.
 */
PAGX_TEST(PAGXRuntimeTest, PlaybackPositionSeekEndConsistency) {
  const int64_t D = 1'000'000;

  auto once = MakeAnimationFixture(pagx::LoopMode::Once);
  ASSERT_TRUE(once.animation != nullptr);
  once.animation->setCurrentTime(D);
  // Once has no wrap: progress and evaluation both stop at duration.
  EXPECT_EQ(once.animation->playbackPosition(), D);
  EXPECT_EQ(once.animation->currentTime(), D);

  auto loop = MakeAnimationFixture(pagx::LoopMode::Loop);
  ASSERT_TRUE(loop.animation != nullptr);
  loop.animation->setCurrentTime(D);
  // Loop wraps: seek-to-end shows a full progress bar, but the evaluated frame is the start
  // (seamless loop t == duration equals t == 0).
  EXPECT_EQ(loop.animation->playbackPosition(), D);
  EXPECT_EQ(loop.animation->currentTime(), 0);

  auto pingPong = MakeAnimationFixture(pagx::LoopMode::PingPong);
  ASSERT_TRUE(pingPong.animation != nullptr);
  pingPong.animation->setCurrentTime(2 * D);
  // PingPong period boundary is the return to the start of the round trip, so evaluation is 0
  // while the progress bar sits at period.
  EXPECT_EQ(pingPong.animation->playbackPosition(), 2 * D);
  EXPECT_EQ(pingPong.animation->currentTime(), 0);
}

struct ResourceFanoutFixture {
  std::shared_ptr<pagx::PAGXDocument> document;
  pagx::Layer* firstLayer = nullptr;
  pagx::Layer* secondLayer = nullptr;
  pagx::Fill* firstFill = nullptr;
  pagx::Fill* secondFill = nullptr;
};

static ResourceFanoutFixture MakeResourceFanoutFixture() {
  ResourceFanoutFixture fixture;
  fixture.document = pagx::PAGXDocument::Make(100, 100);
  fixture.firstLayer = fixture.document->makeNode<pagx::Layer>("first-layer");
  fixture.secondLayer = fixture.document->makeNode<pagx::Layer>("second-layer");
  fixture.firstFill = fixture.document->makeNode<pagx::Fill>("first-fill");
  fixture.secondFill = fixture.document->makeNode<pagx::Fill>("second-fill");
  auto* firstRectangle = fixture.document->makeNode<pagx::Rectangle>();
  auto* secondRectangle = fixture.document->makeNode<pagx::Rectangle>();
  firstRectangle->size = {40, 40};
  secondRectangle->size = {40, 40};
  fixture.firstLayer->contents = {firstRectangle, fixture.firstFill};
  fixture.secondLayer->contents = {secondRectangle, fixture.secondFill};
  fixture.document->layers = {fixture.firstLayer, fixture.secondLayer};
  return fixture;
}

/**
 * Shared resource writes reach independent painter colors once, while painter-local writes do not
 * affect siblings and make resource readback unavailable until all endpoints agree again.
 */
PAGX_TEST(PAGXRuntimeTest, SharedSolidColorResourceFanout) {
  auto fixture = MakeResourceFanoutFixture();
  auto* solid = fixture.document->makeNode<pagx::SolidColor>("shared-color");
  solid->color = {0, 0, 0, 1};
  fixture.firstFill->color = solid;
  fixture.secondFill->color = solid;
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  auto first = build.binding.get<tgfx::FillStyle>(fixture.firstFill);
  auto second = build.binding.get<tgfx::FillStyle>(fixture.secondFill);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  auto firstColor = std::static_pointer_cast<tgfx::SolidColor>(first->colorSource());
  auto secondColor = std::static_pointer_cast<tgfx::SolidColor>(second->colorSource());
  ASSERT_NE(firstColor, secondColor);
  build.binding.addResourceEndpoint(solid, fixture.firstFill, firstColor, firstColor.get());
  EXPECT_TRUE(build.binding.isResourceEndpoint(solid, firstColor.get()));
  EXPECT_TRUE(build.binding.isResourceEndpoint(solid, secondColor.get()));
  EXPECT_FALSE(build.binding.isResourceEndpoint(solid, firstColor.get(), 1));
  EXPECT_FALSE(build.binding.isResourceEndpoint(fixture.firstFill, first.get()));
  std::vector<pagx::RuntimeResourceEndpoint> endpoints;
  build.binding.collectResourceEndpoints(endpoints);
  ASSERT_EQ(endpoints.size(), 2u);
  for (const auto& endpoint : endpoints) {
    EXPECT_EQ(endpoint.node, solid);
    EXPECT_TRUE(endpoint.identity == firstColor.get() || endpoint.identity == secondColor.get());
    EXPECT_EQ(endpoint.index, 0u);
  }

  ASSERT_TRUE(build.binding.apply(solid, "color", pagx::Color{0, 1, 0, 1}, 0.5f));
  EXPECT_FLOAT_EQ(firstColor->color().green, 0.5f);
  EXPECT_FLOAT_EQ(secondColor->color().green, 0.5f);
  pagx::KeyValue readback;
  ASSERT_TRUE(build.binding.read(solid, "color", &readback));
  EXPECT_FLOAT_EQ(std::get<pagx::Color>(readback).green, 0.5f);

  ASSERT_TRUE(build.binding.apply(solid, "color", pagx::Color{1, 0, 0, 1}, 1));
  EXPECT_EQ(firstColor->color(), tgfx::Color::Red());
  EXPECT_EQ(secondColor->color(), tgfx::Color::Red());
  ASSERT_TRUE(build.binding.apply(fixture.firstFill, "color", pagx::Color{0, 0, 1, 1}, 1));
  EXPECT_EQ(firstColor->color(), tgfx::Color::Blue());
  EXPECT_EQ(secondColor->color(), tgfx::Color::Red());
  readback = 42.0f;
  EXPECT_FALSE(build.binding.read(solid, "color", &readback));
  EXPECT_EQ(std::get<float>(readback), 42);
  ASSERT_TRUE(build.binding.read(fixture.firstFill, "color", &readback));
  EXPECT_EQ(std::get<pagx::Color>(readback), (pagx::Color{0, 0, 1, 1}));
  ASSERT_TRUE(build.binding.apply(solid, "color", pagx::Color{0, 0, 0, 1}, 1));
  EXPECT_TRUE(build.binding.read(solid, "color", &readback));
  EXPECT_EQ(solid->color, (pagx::Color{0, 0, 0, 1}));
}

/**
 * Gradient and ColorStop channels address every painter instance and deduplicate a repeated
 * gradient/index registration without applying fractional mix twice.
 */
PAGX_TEST(PAGXRuntimeTest, SharedGradientAndColorStopFanout) {
  auto fixture = MakeResourceFanoutFixture();
  auto* gradient = fixture.document->makeNode<pagx::LinearGradient>();
  gradient->startPoint = {0, 0};
  gradient->endPoint = {40, 0};
  auto* stop = fixture.document->makeNode<pagx::ColorStop>();
  auto* endStop = fixture.document->makeNode<pagx::ColorStop>();
  stop->color = {0, 0, 0, 1};
  stop->offset = 0;
  endStop->color = {1, 1, 1, 1};
  endStop->offset = 1;
  gradient->colorStops = {stop, endStop, endStop};
  fixture.firstFill->color = gradient;
  fixture.secondFill->color = gradient;
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  auto first = build.binding.get<tgfx::FillStyle>(fixture.firstFill);
  auto second = build.binding.get<tgfx::FillStyle>(fixture.secondFill);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  auto firstGradient = std::static_pointer_cast<tgfx::LinearGradient>(first->colorSource());
  auto secondGradient = std::static_pointer_cast<tgfx::LinearGradient>(second->colorSource());
  ASSERT_NE(firstGradient, secondGradient);
  auto duplicate = std::make_shared<pagx::RuntimeColorStop>();
  duplicate->gradient = firstGradient;
  duplicate->index = 0;
  build.binding.addResourceEndpoint(stop, fixture.firstFill, duplicate, firstGradient.get(), 0);
  EXPECT_TRUE(build.binding.isResourceEndpoint(stop, firstGradient.get(), 0));
  EXPECT_TRUE(build.binding.isResourceEndpoint(stop, secondGradient.get(), 0));
  EXPECT_FALSE(build.binding.isResourceEndpoint(stop, duplicate.get(), 0));
  EXPECT_FALSE(build.binding.isResourceEndpoint(stop, firstGradient.get(), 1));
  EXPECT_TRUE(build.binding.isResourceEndpoint(endStop, firstGradient.get(), 1));
  EXPECT_TRUE(build.binding.isResourceEndpoint(endStop, firstGradient.get(), 2));

  ASSERT_TRUE(build.binding.apply(gradient, "startPoint.x", 20.0f, 0.5f));
  EXPECT_FLOAT_EQ(firstGradient->startPoint().x, 10);
  EXPECT_FLOAT_EQ(secondGradient->startPoint().x, 10);
  ASSERT_TRUE(build.binding.apply(stop, "offset", 1.0f, 0.5f));
  EXPECT_FLOAT_EQ(firstGradient->positions()[0], 0.5f);
  EXPECT_FLOAT_EQ(secondGradient->positions()[0], 0.5f);
  ASSERT_TRUE(build.binding.apply(stop, "color", pagx::Color{0, 1, 0, 1}, 0.5f));
  EXPECT_FLOAT_EQ(firstGradient->colors()[0].green, 0.5f);
  EXPECT_FLOAT_EQ(secondGradient->colors()[0].green, 0.5f);
  pagx::KeyValue readback;
  EXPECT_TRUE(build.binding.read(stop, "offset", &readback));
  EXPECT_TRUE(build.binding.read(stop, "color", &readback));

  firstGradient->setPositions({0, 1, 1});
  readback = 42.0f;
  EXPECT_FALSE(build.binding.read(stop, "offset", &readback));
  EXPECT_EQ(std::get<float>(readback), 42);
  ASSERT_TRUE(build.binding.apply(stop, "offset", 1.0f, 1));
  EXPECT_FLOAT_EQ(firstGradient->positions()[0], 1);
  EXPECT_FLOAT_EQ(secondGradient->positions()[0], 1);
  EXPECT_TRUE(build.binding.read(stop, "offset", &readback));
  ASSERT_TRUE(build.binding.apply(stop, "color", pagx::Color{1, 0, 0, 1}, 1));
  EXPECT_EQ(firstGradient->colors()[0], tgfx::Color::Red());
  EXPECT_EQ(secondGradient->colors()[0], tgfx::Color::Red());
  ASSERT_TRUE(build.binding.apply(stop, "offset", 0.0f, 1));
  ASSERT_TRUE(build.binding.apply(endStop, "offset", 0.0f, 0.5f));
  EXPECT_FLOAT_EQ(firstGradient->positions()[1], 0.5f);
  EXPECT_FLOAT_EQ(firstGradient->positions()[2], 0.5f);
  EXPECT_FLOAT_EQ(secondGradient->positions()[1], 0.5f);
  EXPECT_FLOAT_EQ(secondGradient->positions()[2], 0.5f);
  EXPECT_TRUE(build.binding.read(endStop, "offset", &readback));
}

/**
 * Refresh removes only the replaced painter's resource endpoints and rebuilds reverse indices
 * from runtime ownership rather than the painter's already changed authored color reference.
 */
PAGX_TEST(PAGXRuntimeTest, ResourceFanoutRefreshAndRemove) {
  auto fixture = MakeResourceFanoutFixture();
  auto* original = fixture.document->makeNode<pagx::SolidColor>();
  original->color = {0, 0, 0, 1};
  auto* replacement = fixture.document->makeNode<pagx::SolidColor>();
  replacement->color = {0, 0, 1, 1};
  fixture.firstFill->color = original;
  fixture.secondFill->color = original;
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get());
  auto firstLayer = build.binding.get<tgfx::Layer>(fixture.firstLayer);
  auto oldFirst = build.binding.get<tgfx::FillStyle>(fixture.firstFill);
  auto second = build.binding.get<tgfx::FillStyle>(fixture.secondFill);
  ASSERT_NE(oldFirst, nullptr);
  ASSERT_NE(second, nullptr);
  auto oldColor = std::static_pointer_cast<tgfx::SolidColor>(oldFirst->colorSource());
  auto secondColor = std::static_pointer_cast<tgfx::SolidColor>(second->colorSource());
  fixture.firstFill->color = replacement;
  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(fixture.firstLayer, &build.binding,
                                                      fixture.document.get()));
  EXPECT_EQ(build.binding.get<tgfx::Layer>(fixture.firstLayer), firstLayer);
  EXPECT_FALSE(build.binding.isColorSourceShared(original, fixture.secondFill));
  EXPECT_FALSE(build.binding.isResourceEndpoint(original, oldColor.get()));
  EXPECT_TRUE(build.binding.isResourceEndpoint(original, secondColor.get()));
  ASSERT_TRUE(build.binding.apply(original, "color", pagx::Color{1, 0, 0, 1}, 0.5f));
  EXPECT_EQ(oldColor->color(), tgfx::Color::Black());
  EXPECT_FLOAT_EQ(secondColor->color().red, 0.5f);

  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(fixture.firstLayer, &build.binding,
                                                      fixture.document.get()));
  auto refreshed = build.binding.get<tgfx::FillStyle>(fixture.firstFill);
  ASSERT_NE(refreshed, nullptr);
  auto refreshedColor = std::static_pointer_cast<tgfx::SolidColor>(refreshed->colorSource());
  ASSERT_TRUE(build.binding.apply(replacement, "color", pagx::Color{1, 0, 0, 1}, 0.5f));
  EXPECT_FLOAT_EQ(refreshedColor->color().red, 0.5f);
  EXPECT_FLOAT_EQ(refreshedColor->color().blue, 0.5f);
  fixture.secondLayer->contents.pop_back();
  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(fixture.secondLayer, &build.binding,
                                                      fixture.document.get()));
  EXPECT_FALSE(build.binding.contains(fixture.secondFill));
  EXPECT_FALSE(build.binding.contains(original));
  EXPECT_TRUE(build.binding.contains(replacement));
  EXPECT_FALSE(build.binding.apply(original, "color", pagx::Color{0, 1, 0, 1}, 1));
  build.binding.remove(fixture.firstFill);
  EXPECT_FALSE(build.binding.contains(replacement));
}

/**
 * Shared image patterns update independent painters and compare the underlying image rather than
 * fresh PAGImage wrapper identities, retaining resources only while a painter still owns them.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, SharedImagePatternFanoutAndReadback) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto fixture = MakeResourceFanoutFixture();
  tgfx::Bitmap firstBitmap(1, 1, false, false);
  tgfx::Bitmap secondBitmap(2, 2, false, false);
  firstBitmap.clear();
  secondBitmap.clear();
  auto firstImage = tgfx::Image::MakeFrom(firstBitmap);
  auto secondImage = tgfx::Image::MakeFrom(secondBitmap);
  ASSERT_NE(firstImage, nullptr);
  ASSERT_NE(secondImage, nullptr);
  auto* image = fixture.document->makeNode<pagx::Image>();
  image->runtimeImage = pagx::MakeFrom(firstImage);
  auto* pattern = fixture.document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  fixture.firstFill->color = pattern;
  fixture.secondFill->color = pattern;
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  auto firstFill = build.binding.get<tgfx::FillStyle>(fixture.firstFill);
  auto secondFill = build.binding.get<tgfx::FillStyle>(fixture.secondFill);
  ASSERT_NE(firstFill, nullptr);
  ASSERT_NE(secondFill, nullptr);
  auto firstPattern = std::static_pointer_cast<tgfx::ImagePattern>(firstFill->colorSource());
  auto secondPattern = std::static_pointer_cast<tgfx::ImagePattern>(secondFill->colorSource());
  ASSERT_NE(firstPattern, secondPattern);
  pagx::KeyValue readback;
  EXPECT_TRUE(build.binding.read(pattern, "image", &readback));
  auto replacement = pagx::MakeFrom(secondImage);
  ASSERT_TRUE(build.binding.apply(pattern, "image", replacement, 0.5f));
  EXPECT_EQ(firstPattern->image(), secondImage);
  EXPECT_EQ(secondPattern->image(), secondImage);
  EXPECT_TRUE(build.binding.read(pattern, "image", &readback));
  firstPattern->setImage(firstImage);
  readback = 42.0f;
  EXPECT_FALSE(build.binding.read(pattern, "image", &readback));
  EXPECT_EQ(std::get<float>(readback), 42);
  ASSERT_TRUE(build.binding.apply(pattern, "image", replacement, 1));
  EXPECT_TRUE(build.binding.read(pattern, "image", &readback));
  build.binding.remove(fixture.firstFill);
  EXPECT_TRUE(build.binding.contains(pattern));
  EXPECT_TRUE(build.binding.contains(image));
  build.binding.remove(fixture.secondFill);
  EXPECT_FALSE(build.binding.contains(pattern));
  EXPECT_FALSE(build.binding.contains(image));
  EXPECT_FALSE(build.binding.isImageShared(image, nullptr));
      // clang-format on
  )
}

/**
 * Session-local runtime builders leave authored text/font nodes unchanged, while ordinary runtime
 * builds preserve the node-cache contract required by live scene refresh.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, RuntimeExportBuildKeepsTextProductsLocal) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = document->makeNode<pagx::Font>();
  font->unitsPerEm = 100;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L20 0 L20 20 L0 20 Z");
  glyph->advance = 20;
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>();
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1};
  run->anchors = {{0, 0}};
  text->glyphRuns = {run};
  auto* layer = document->makeNode<pagx::Layer>();
  layer->contents = {text};
  document->layers = {layer};
  auto* composition = document->makeNode<pagx::Composition>();
  composition->layers = {layer};
  document->applyLayout();
  ASSERT_NE(text->glyphData(), nullptr);
  ASSERT_EQ(text->glyphData()->textBlob, nullptr);
  ASSERT_EQ(font->renderCache, nullptr);
  size_t glyphCount = 0;
  ASSERT_TRUE(pagx::LayerBuilder::GetLayoutGlyphCount(text, &glyphCount));
  EXPECT_EQ(glyphCount, 1u);
  auto topLevel = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  auto subtree = pagx::LayerBuilder::BuildCompositionSubtree(composition, true);
  auto secondText = subtree.binding.get<tgfx::Text>(text);
  auto firstText = topLevel.binding.get<tgfx::Text>(text);
  ASSERT_NE(firstText, nullptr);
  ASSERT_NE(secondText, nullptr);
  EXPECT_NE(firstText, secondText);
  ASSERT_EQ(topLevel.layerMap.count(layer), 1u);
  ASSERT_EQ(subtree.layerMap.count(layer), 1u);
  EXPECT_EQ(topLevel.layerMap.find(layer)->second, topLevel.binding.get<tgfx::Layer>(layer));
  EXPECT_EQ(subtree.layerMap.find(layer)->second, subtree.binding.get<tgfx::Layer>(layer));
  EXPECT_NE(firstText->textBlob(), nullptr);
  EXPECT_NE(secondText->textBlob(), nullptr);
  ASSERT_EQ(topLevel.authorFonts.size(), 1u);
  ASSERT_EQ(subtree.authorFonts.size(), 1u);
  EXPECT_EQ(topLevel.authorFonts.begin()->second, font);
  EXPECT_EQ(subtree.authorFonts.begin()->second, font);
  ASSERT_EQ(topLevel.authorTypefaces.size(), 1u);
  EXPECT_EQ(topLevel.authorFonts.begin()->first, topLevel.authorTypefaces[0].get());
  EXPECT_EQ(text->glyphData()->textBlob, nullptr);
  EXPECT_TRUE(text->glyphData()->anchors.empty());
  EXPECT_EQ(font->renderCache, nullptr);
  auto ordinary = pagx::LayerBuilder::BuildForRuntime(document.get());
  ASSERT_NE(ordinary.root, nullptr);
  EXPECT_NE(text->glyphData()->textBlob, nullptr);
  EXPECT_NE(font->renderCache, nullptr);
  EXPECT_TRUE(ordinary.authorFonts.empty());
  EXPECT_TRUE(ordinary.authorTypefaces.empty());
      // clang-format on
  )
}

template <typename T>
static pagx::TypedChannel<T>* AddRuntimeChannel(pagx::PAGXDocument* document,
                                                pagx::Animation* animation,
                                                const std::string& target,
                                                const std::string& channelName, const T& value) {
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = target;
  auto* channel = document->makeNode<pagx::TypedChannel<T>>();
  channel->name = channelName;
  channel->keyframes = {{0, value, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  object->channels = {channel};
  animation->objects.push_back(object);
  return channel;
}

/**
 * Content clocks preserve offset and loop semantics at extreme signed values without producing
 * unrepresentable periods or touching the output when a clock is invalid.
 */
PAGX_TEST(PAGXRuntimeTest, SharedContentClockSignedBoundaries) {
  struct ClockCase {
    int64_t elapsed;
    int64_t offset;
    pagx::LoopMode loop;
    int64_t expected;
  };
  const ClockCase cases[] = {
      {0, 5, pagx::LoopMode::Once, 0},
      {12, 5, pagx::LoopMode::Once, 7},
      {20, 5, pagx::LoopMode::Once, 10},
      {0, -5, pagx::LoopMode::Once, 5},
      {10, 0, pagx::LoopMode::Loop, 0},
      {0, 5, pagx::LoopMode::Loop, 5},
      {15, 0, pagx::LoopMode::PingPong, 5},
      {20, 0, pagx::LoopMode::PingPong, 0},
      {INT64_MAX, INT64_MIN, pagx::LoopMode::Once, 10},
      {INT64_MIN, INT64_MAX, pagx::LoopMode::Once, 0},
      {INT64_MAX, INT64_MAX - 5, pagx::LoopMode::Once, 5},
      {INT64_MAX, INT64_MIN, pagx::LoopMode::Loop, 5},
      {INT64_MAX, INT64_MIN, pagx::LoopMode::PingPong, 5},
  };
  for (const auto& clock : cases) {
    int64_t content = -1;
    ASSERT_TRUE(pagx::ResolveContentTime(clock.elapsed, clock.offset, 10, clock.loop, &content));
    EXPECT_EQ(content, clock.expected);
  }
  int64_t unchanged = 42;
  EXPECT_FALSE(pagx::ResolveContentTime(0, 0, 0, pagx::LoopMode::Once, &unchanged));
  EXPECT_FALSE(pagx::ResolveContentTime(0, 0, INT64_MAX, pagx::LoopMode::PingPong, &unchanged));
  EXPECT_EQ(unchanged, 42);
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  animation->frameRate = 60;
  ASSERT_TRUE(pagx::AnimationDurationUs(animation, &unchanged));
  EXPECT_EQ(unchanged, 1000000);
  unchanged = 0;
  animation->frameRate = std::numeric_limits<float>::infinity();
  EXPECT_TRUE(pagx::AnimationDurationUs(animation, &unchanged));
  EXPECT_EQ(unchanged, 1000000);
  unchanged = 0;
  animation->frameRate = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(pagx::AnimationDurationUs(animation, &unchanged));
  EXPECT_EQ(unchanged, 1000000);
  animation->frameRate = std::numeric_limits<float>::min();
  EXPECT_FALSE(pagx::AnimationDurationUs(animation, &unchanged));
  EXPECT_EQ(unchanged, 1000000);
  ASSERT_TRUE(pagx::FramesToUsChecked(-60, 60, &unchanged));
  EXPECT_EQ(unchanged, -1000000);
  EXPECT_FALSE(pagx::FramesToUsChecked(INT64_MAX, 1, &unchanged));
  EXPECT_FALSE(pagx::FramesToUsChecked(INT64_MIN, 1, &unchanged));
  EXPECT_FALSE(pagx::FramesToUsChecked(0, std::numeric_limits<float>::quiet_NaN(), &unchanged));
  EXPECT_FALSE(pagx::FramesToUsChecked(0, std::numeric_limits<float>::infinity(), &unchanged));
  EXPECT_EQ(unchanged, -1000000);
  animation->frameRate = 60;
  animation->loop = static_cast<pagx::LoopMode>(255);
  EXPECT_FALSE(pagx::AnimationDurationUs(animation, &unchanged));
  EXPECT_FALSE(pagx::ResolveAnimationContentTime(animation, 0, 0, &unchanged));
  EXPECT_EQ(unchanged, -1000000);
}

/**
 * Both live playback and private binding evaluation use the same merged layer priority, content
 * clock and writer payload conversion instead of maintaining an export-only animation evaluator.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, PrivateAnimationEvaluationMatchesLivePlayback) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto fixture = MakeResourceFanoutFixture();
  auto* solid = fixture.document->makeNode<pagx::SolidColor>("shared");
  solid->color = {0, 0, 0, 1};
  fixture.firstFill->color = solid;
  fixture.secondFill->color = solid;
  auto* animation = fixture.document->makeNode<pagx::Animation>("main");
  animation->duration = 60;
  animation->frameRate = 60;
  animation->loop = pagx::LoopMode::Once;
  fixture.document->animations = {animation};
  animation->objects.push_back(nullptr);
  AddRuntimeChannel(fixture.document.get(), animation, "first-layer", "x", 50.0f);
  auto matrix = pagx::Matrix{};
  matrix.tx = 20;
  AddRuntimeChannel(fixture.document.get(), animation, "first-layer", "matrix", matrix);
  AddRuntimeChannel(fixture.document.get(), animation, "first-layer", "blendMode",
                    std::string("multiply"));
  auto* color = AddRuntimeChannel(fixture.document.get(), animation, "shared", "color",
                                  pagx::Color{0, 0, 0, 1});
  color->keyframes = {{0, pagx::Color{0, 0, 0, 1}}, {60, pagx::Color{0, 1, 0, 1}}};
  fixture.document->applyLayout();
  auto privateBuild = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  auto targets =
      pagx::ResolveAnimationTargets(animation, &privateBuild.binding, fixture.document.get());
  ASSERT_EQ(targets.size(), 2u);
  ASSERT_EQ(targets[0].second.size(), 2u);
  EXPECT_EQ(targets[0].second[0]->name, "matrix");
  EXPECT_EQ(targets[0].second[1]->name, "blendMode");
  ASSERT_TRUE(pagx::ApplyAnimationToBinding(animation, &privateBuild.binding,
                                            fixture.document.get(), 500000, 0, 0.5f));
  auto scene = pagx::PAGScene::Make(fixture.document);
  ASSERT_NE(scene, nullptr);
  auto liveAnimation = scene->getAnimation("main");
  ASSERT_NE(liveAnimation, nullptr);
  liveAnimation->setCurrentTime(500000);
  liveAnimation->apply(0.5f);
  auto* liveBinding = scene->mutableBinding();
  ASSERT_NE(liveBinding, nullptr);
  const pagx::Node* nodes[] = {fixture.firstLayer, solid};
  for (const auto* node : nodes) {
    const auto* channel = node == fixture.firstLayer ? "x" : "color";
    pagx::KeyValue privateValue;
    pagx::KeyValue liveValue;
    ASSERT_TRUE(privateBuild.binding.read(node, channel, &privateValue));
    ASSERT_TRUE(liveBinding->read(node, channel, &liveValue));
    EXPECT_EQ(privateValue, liveValue);
  }
  auto privateLayer = privateBuild.binding.get<tgfx::Layer>(fixture.firstLayer);
  EXPECT_FLOAT_EQ(privateLayer->matrix().getTranslateX(), 10);
  EXPECT_EQ(privateLayer->blendMode(), tgfx::BlendMode::Multiply);
  auto* invalid = AddRuntimeChannel(fixture.document.get(), animation, "first-layer", "alpha", 2);
  EXPECT_FALSE(pagx::ApplyAnimationToBinding(animation, &privateBuild.binding,
                                             fixture.document.get(), 500000, 0, 1));
  invalid->name = "unknown-channel";
  EXPECT_FALSE(pagx::ApplyAnimationToBinding(animation, &privateBuild.binding,
                                             fixture.document.get(), 500000, 0, 1));
  animation->objects.pop_back();
  auto* runtimeEnum = AddRuntimeChannel(fixture.document.get(), animation, "first-layer",
                                        "blendMode", static_cast<int>(pagx::BlendMode::Screen));
  EXPECT_TRUE(pagx::ApplyAnimationToBinding(animation, &privateBuild.binding,
                                            fixture.document.get(), 500000, 0, 1));
  EXPECT_EQ(privateLayer->blendMode(), tgfx::BlendMode::Screen);
  runtimeEnum->keyframes[0].value = INT32_MAX;
  EXPECT_FALSE(pagx::ApplyAnimationToBinding(animation, &privateBuild.binding,
                                             fixture.document.get(), 500000, 0, 1));
  EXPECT_EQ(privateLayer->blendMode(), tgfx::BlendMode::Multiply);
      // clang-format on
  )
}

/**
 * ImageRef values resolve against the owning document, consume supplied runtime images and update
 * all real pattern instances without writing decoded products back into template resources.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, AnimationImageRefMaterializesRuntimePayload) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto fixture = MakeResourceFanoutFixture();
  tgfx::Bitmap originalBitmap(1, 1, false, false);
  tgfx::Bitmap replacementBitmap(2, 2, false, false);
  originalBitmap.clear();
  replacementBitmap.clear();
  auto originalImage = tgfx::Image::MakeFrom(originalBitmap);
  auto replacementImage = tgfx::Image::MakeFrom(replacementBitmap);
  ASSERT_NE(originalImage, nullptr);
  ASSERT_NE(replacementImage, nullptr);
  auto* original = fixture.document->makeNode<pagx::Image>("original");
  auto* replacement = fixture.document->makeNode<pagx::Image>("replacement");
  original->runtimeImage = pagx::MakeFrom(originalImage);
  replacement->runtimeImage = pagx::MakeFrom(replacementImage);
  auto* pattern = fixture.document->makeNode<pagx::ImagePattern>("pattern");
  pattern->image = original;
  fixture.firstFill->color = pattern;
  fixture.secondFill->color = pattern;
  auto* animation = fixture.document->makeNode<pagx::Animation>();
  animation->duration = 60;
  animation->frameRate = 60;
  auto* channel = AddRuntimeChannel(fixture.document.get(), animation, "pattern", "image",
                                    pagx::ImageRef{"replacement"});
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  ASSERT_TRUE(
      pagx::ApplyAnimationToBinding(animation, &build.binding, fixture.document.get(), 0, 0, 1));
  for (const auto* fill : {fixture.firstFill, fixture.secondFill}) {
    auto runtimeFill = build.binding.get<tgfx::FillStyle>(fill);
    ASSERT_NE(runtimeFill, nullptr);
    auto runtimePattern = std::static_pointer_cast<tgfx::ImagePattern>(runtimeFill->colorSource());
    EXPECT_EQ(runtimePattern->image(), replacementImage);
  }
  channel->keyframes[0].value.id = "missing";
  EXPECT_FALSE(
      pagx::ApplyAnimationToBinding(animation, &build.binding, fixture.document.get(), 0, 0, 1));
  channel->keyframes[0].value.id = "pattern";
  EXPECT_FALSE(
      pagx::ApplyAnimationToBinding(animation, &build.binding, fixture.document.get(), 0, 0, 1));
  EXPECT_EQ(pattern->image, original);
  EXPECT_EQ(pagx::LayerBuilder::GetTGFXImage(replacement->runtimeImage), replacementImage);
  auto encoded =
      tgfx::ImageCodec::Encode(tgfx::Pixmap(replacementBitmap), tgfx::EncodedFormat::PNG, 100);
  ASSERT_NE(encoded, nullptr);
  replacement->runtimeImage = nullptr;
  replacement->data = pagx::Data::MakeWithCopy(encoded->data(), encoded->size());
  channel->keyframes[0].value.id = "replacement";
  ASSERT_TRUE(
      pagx::ApplyAnimationToBinding(animation, &build.binding, fixture.document.get(), 0, 0, 1));
  pagx::KeyValue readback;
  ASSERT_TRUE(build.binding.read(pattern, "image", &readback));
  EXPECT_EQ(pagx::LayerBuilder::GetTGFXImage(std::get<std::shared_ptr<pagx::PAGImage>>(readback))
                ->width(),
            2);
  EXPECT_EQ(replacement->runtimeImage, nullptr);
  replacement->data = nullptr;
  replacement->filePath =
      "data:image/png;base64," + pagx::Base64Encode(encoded->bytes(), encoded->size());
  ASSERT_TRUE(
      pagx::ApplyAnimationToBinding(animation, &build.binding, fixture.document.get(), 0, 0, 1));
  ASSERT_TRUE(build.binding.read(pattern, "image", &readback));
  EXPECT_EQ(pagx::LayerBuilder::GetTGFXImage(std::get<std::shared_ptr<pagx::PAGImage>>(readback))
                ->width(),
            2);
  replacement->filePath = ProjectPath::Absolute("resources/apitest/imageReplacement.png");
  EXPECT_TRUE(
      pagx::ApplyAnimationToBinding(animation, &build.binding, fixture.document.get(), 0, 0, 1));
  EXPECT_EQ(replacement->runtimeImage, nullptr);
      // clang-format on
  )
}

/**
 * Dynamic point targets reject overflowing indices, inconsistent verb arrays and incorrect value
 * types before changing the actual runtime geometry.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, RuntimePathPointWriterChecksPayloadAndStructure) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* path = document->makeNode<pagx::Path>("path");
  path->data = document->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M0 0 L20 20");
  layer->contents = {path};
  document->layers = {layer};
  document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  auto runtimePath = build.binding.get<tgfx::ShapePath>(path);
  ASSERT_NE(runtimePath, nullptr);
  EXPECT_TRUE(build.binding.hasWriter(path, "point1.x"));
  EXPECT_FALSE(build.binding.hasWriter(path, "point2.x"));
  EXPECT_FALSE(build.binding.hasWriter(path, "point184467440737095516160.x"));
  auto before = runtimePath->path();
  EXPECT_FALSE(build.binding.apply(path, "point1.x", 10, 1));
  EXPECT_FALSE(build.binding.apply(path, "point1.x", std::numeric_limits<float>::infinity(), 1));
  EXPECT_EQ(runtimePath->path(), before);
  EXPECT_TRUE(build.binding.apply(path, "point1.x", 40.0f, 0.5f));
  EXPECT_FLOAT_EQ(runtimePath->path().getBounds().right, 30);
  path->data->_verbs.push_back(pagx::PathVerb::Cubic);
  auto invalid = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  EXPECT_FALSE(invalid.binding.hasWriter(path, "point1.x"));
  EXPECT_FALSE(invalid.binding.apply(path, "point1.x", 40.0f, 1));
      // clang-format on
  )
}

/**
 * Nested timeline offsets that overflow the microsecond clock are reported and never spawned with
 * a fabricated zero evaluation offset. Valid signed offsets use the normalized frame rate, and an
 * invalid authored frame rate falls back to the default rate for duration and offset conversion.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, NestedAnimationSpawnRejectsInvalidClock) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* animation = document->makeNode<pagx::Animation>("nested");
  animation->duration = 60;
  animation->frameRate = 60;
  auto* slot = document->makeNode<pagx::Layer>();
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "nested";
  driver->evaluationOffset = INT64_MAX;
  auto* authorDriver = driver.get();
  slot->timelines.push_back(std::move(driver));
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_NE(scene, nullptr);
  auto composition = std::shared_ptr<pagx::PAGComposition>(
      new pagx::PAGComposition(slot, tgfx::Layer::Make(), scene));
  composition->document = document.get();
  composition->spawnTimelines(scene);
  EXPECT_TRUE(composition->timelines.empty());
  ASSERT_FALSE(document->errors.empty());
  EXPECT_NE(document->errors.back().find("Invalid animation clock or evaluation offset"),
            std::string::npos);
  authorDriver->evaluationOffset = -30;
  composition->spawnTimelines(scene);
  ASSERT_EQ(composition->timelines.size(), 1u);
  auto runtime = std::static_pointer_cast<pagx::PAGAnimation>(composition->timelines[0]);
  EXPECT_EQ(runtime->evaluationOffsetUs, -500000);
  animation->frameRate = std::numeric_limits<float>::infinity();
  composition->spawnTimelines(scene);
  ASSERT_EQ(composition->timelines.size(), 1u);
  auto normalized = std::static_pointer_cast<pagx::PAGAnimation>(composition->timelines[0]);
  EXPECT_EQ(normalized->duration(), 1000000);
  EXPECT_EQ(normalized->evaluationOffsetUs, -500000);
      // clang-format on
  )
}

/**
 * All actual layer copies are exposed in construction order while ordinary runtime lookup keeps
 * its last-target identity and the historical first-copy layer map remains unchanged.
 */
PAGX_TEST(PAGXRuntimeTest, RuntimeBuildExportsActualLayerCopies) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  document->layers = {layer, layer};
  auto* composition = document->makeNode<pagx::Composition>();
  composition->layers = {layer, layer};
  document->applyLayout();
  auto top = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  auto subtree = pagx::LayerBuilder::BuildCompositionSubtree(composition, true);
  for (const auto* build : {&top, &subtree}) {
    auto copies = build->layerCopies.find(layer);
    ASSERT_NE(copies, build->layerCopies.end());
    ASSERT_EQ(copies->second.size(), 2u);
    EXPECT_NE(copies->second[0], copies->second[1]);
    ASSERT_EQ(build->root->children().size(), 2u);
    EXPECT_EQ(copies->second[0], build->root->children()[0]);
    EXPECT_EQ(copies->second[1], build->root->children()[1]);
    auto first = build->layerMap.find(layer);
    ASSERT_NE(first, build->layerMap.end());
    EXPECT_EQ(first->second, copies->second[0]);
    EXPECT_EQ(build->binding.get<tgfx::Layer>(layer), copies->second[1]);
  }
}

/**
 * Glyph budgeting uses the real pre-layout run count once, never source UTF-8 byte length or both
 * embedded and runtime runs, and does not create text/font render products while counting.
 */
PAGX_TEST_PRIVATE(PAGXRuntimeTest, LayoutGlyphBudgetUsesActualRuns) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* text = document->makeNode<pagx::Text>();
  text->text = "not a glyph count";
  auto* font = document->makeNode<pagx::Font>();
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L20 20");
  font->glyphs = {glyph};
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->glyphs = {1, 1, 1};
  auto* invalidRun = document->makeNode<pagx::GlyphRun>();
  invalidRun->glyphs = {1, 1};
  text->glyphRuns = {run, invalidRun};
  ASSERT_NE(text->glyphData(), nullptr);
  size_t count = 0;
  ASSERT_TRUE(pagx::LayerBuilder::GetLayoutGlyphCount(text, &count));
  EXPECT_EQ(count, 3u);
  pagx::TextLayoutGlyphRun layoutRun;
  layoutRun.glyphs = {1, 1};
  text->glyphData()->layoutRuns = {layoutRun};
  ASSERT_TRUE(pagx::LayerBuilder::GetLayoutGlyphCount(text, &count));
  EXPECT_EQ(count, 2u);
  EXPECT_EQ(text->glyphData()->textBlob, nullptr);
  EXPECT_EQ(font->renderCache, nullptr);
  count = 42;
  EXPECT_FALSE(pagx::LayerBuilder::GetLayoutGlyphCount(nullptr, &count));
  EXPECT_EQ(count, 42u);
      // clang-format on
  )
}

/**
 * A refreshed layer rebuilds its runtime selector with the authored range parameters intact.
 */
PAGX_TEST(PAGXRuntimeTest, TextSelectorRefreshKeepsAuthoredParameters) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* modifier = document->makeNode<pagx::TextModifier>();
  auto* selector = document->makeNode<pagx::RangeSelector>();
  selector->start = 1.0f;
  selector->end = 4.0f;
  selector->offset = 2.0f;
  selector->unit = pagx::SelectorUnit::Index;
  selector->shape = pagx::SelectorShape::RampUp;
  selector->easeIn = 0.25f;
  selector->easeOut = 0.75f;
  selector->mode = pagx::SelectorMode::Subtract;
  selector->weight = 0.5f;
  selector->randomOrder = true;
  selector->randomSeed = 7;
  modifier->selectors = {selector};
  layer->contents = {modifier};
  document->layers = {layer};
  document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  auto runtime = build.binding.get<tgfx::RangeSelector>(selector);
  ASSERT_NE(runtime, nullptr);
  EXPECT_FLOAT_EQ(runtime->start(), 1.0f);
  EXPECT_FLOAT_EQ(runtime->end(), 4.0f);
  EXPECT_FLOAT_EQ(runtime->offset(), 2.0f);
  EXPECT_EQ(runtime->unit(), tgfx::SelectorUnit::Index);
  EXPECT_EQ(runtime->shape(), tgfx::SelectorShape::RampUp);
  EXPECT_FLOAT_EQ(runtime->easeIn(), 0.25f);
  EXPECT_FLOAT_EQ(runtime->easeOut(), 0.75f);
  EXPECT_EQ(runtime->mode(), tgfx::SelectorMode::Subtract);
  EXPECT_FLOAT_EQ(runtime->weight(), 0.5f);
  EXPECT_TRUE(runtime->randomOrder());
  EXPECT_EQ(runtime->randomSeed(), 7u);
  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(layer, &build.binding, document.get()));
  auto refreshed = build.binding.get<tgfx::RangeSelector>(selector);
  ASSERT_NE(refreshed, nullptr);
  EXPECT_NE(refreshed, runtime);
  EXPECT_FLOAT_EQ(refreshed->start(), 1.0f);
  EXPECT_FLOAT_EQ(refreshed->end(), 4.0f);
  EXPECT_FLOAT_EQ(refreshed->offset(), 2.0f);
  EXPECT_EQ(refreshed->unit(), tgfx::SelectorUnit::Index);
  EXPECT_EQ(refreshed->shape(), tgfx::SelectorShape::RampUp);
  EXPECT_FLOAT_EQ(refreshed->easeIn(), 0.25f);
  EXPECT_FLOAT_EQ(refreshed->easeOut(), 0.75f);
  EXPECT_EQ(refreshed->mode(), tgfx::SelectorMode::Subtract);
  EXPECT_FLOAT_EQ(refreshed->weight(), 0.5f);
  EXPECT_TRUE(refreshed->randomOrder());
  EXPECT_EQ(refreshed->randomSeed(), 7u);
}

/**
 * Changing a painter's source type rebuilds its accessor table, and a missing image removes its
 * runtime target instead of retaining an unsafe solid-color writer or an invisible stale painter.
 */
PAGX_TEST(PAGXRuntimeTest, PainterRefreshRebuildsTypedAccessors) {
  auto fixture = MakeResourceFanoutFixture();
  auto* solid = fixture.document->makeNode<pagx::SolidColor>();
  fixture.firstFill->color = solid;
  fixture.secondFill->color = solid;
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get());
  auto* layerTarget = build.binding.getTarget(fixture.firstLayer);
  ASSERT_TRUE(build.binding.hasWriter(fixture.firstFill, "color"));
  auto* gradient = fixture.document->makeNode<pagx::LinearGradient>();
  auto* start = fixture.document->makeNode<pagx::ColorStop>();
  auto* end = fixture.document->makeNode<pagx::ColorStop>();
  end->offset = 1;
  gradient->colorStops = {start, end};
  fixture.firstFill->color = gradient;
  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(fixture.firstLayer, &build.binding,
                                                      fixture.document.get()));
  EXPECT_EQ(build.binding.getTarget(fixture.firstLayer), layerTarget);
  EXPECT_FALSE(build.binding.hasWriter(fixture.firstFill, "color"));
  EXPECT_FALSE(build.binding.apply(fixture.firstFill, "color", pagx::Color{1, 0, 0, 1}, 1));
  EXPECT_TRUE(build.binding.hasWriter(fixture.firstFill, "alpha"));
  EXPECT_TRUE(build.binding.hasWriter(start, "color"));
  auto* image = fixture.document->makeNode<pagx::Image>();
  auto* pattern = fixture.document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  fixture.firstFill->color = pattern;
  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(fixture.firstLayer, &build.binding,
                                                      fixture.document.get()));
  EXPECT_EQ(build.binding.getTarget(fixture.firstLayer), layerTarget);
  EXPECT_FALSE(build.binding.contains(fixture.firstFill));
  EXPECT_FALSE(build.binding.contains(gradient));
  EXPECT_FALSE(build.binding.contains(start));
  EXPECT_FALSE(build.binding.contains(end));
  EXPECT_TRUE(build.binding.contains(fixture.secondFill));
  EXPECT_TRUE(build.binding.contains(solid));
}

PAGX_TEST(PAGXRuntimeTest, RuntimeColorsKeepConvertedSRGBValues) {
  const pagx::Color p3Red = {1, 0, 0, 1, pagx::ColorSpace::DisplayP3};
  const pagx::Color p3Blue = {0, 0, 1, 1, pagx::ColorSpace::DisplayP3};
  auto fixture = MakeResourceFanoutFixture();
  auto* solid = fixture.document->makeNode<pagx::SolidColor>();
  solid->color = p3Red;
  fixture.firstFill->color = solid;
  fixture.secondFill->color = solid;
  fixture.document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  auto first = std::static_pointer_cast<tgfx::SolidColor>(
      build.binding.get<tgfx::FillStyle>(fixture.firstFill)->colorSource());
  auto second = std::static_pointer_cast<tgfx::SolidColor>(
      build.binding.get<tgfx::FillStyle>(fixture.secondFill)->colorSource());
  auto converted = pagx::ToTGFX(p3Red);
  EXPECT_EQ(first->color(), converted);
  EXPECT_EQ(second->color(), converted);
  pagx::KeyValue readback = {};
  ASSERT_TRUE(build.binding.read(solid, "color", &readback));
  EXPECT_EQ(std::get<pagx::Color>(readback).colorSpace, pagx::ColorSpace::SRGB);
  ASSERT_TRUE(build.binding.apply(solid, "color", p3Blue, 1));
  EXPECT_EQ(first->color(), pagx::ToTGFX(p3Blue));
  EXPECT_EQ(second->color(), pagx::ToTGFX(p3Blue));
  ASSERT_TRUE(build.binding.apply(fixture.firstFill, "color", p3Red, 1));
  EXPECT_EQ(first->color(), pagx::ToTGFX(p3Red));
  EXPECT_EQ(solid->color, p3Red);

  auto gradientFixture = MakeResourceFanoutFixture();
  auto* gradient = gradientFixture.document->makeNode<pagx::LinearGradient>();
  auto* start = gradientFixture.document->makeNode<pagx::ColorStop>();
  auto* end = gradientFixture.document->makeNode<pagx::ColorStop>();
  start->color = p3Red;
  end->color = {0, 0, 1, 1};
  end->offset = 1;
  gradient->colorStops = {start, end};
  gradientFixture.firstFill->color = gradient;
  gradientFixture.secondFill->color = gradient;
  gradientFixture.document->applyLayout();
  auto gradientBuild = pagx::LayerBuilder::BuildForRuntime(gradientFixture.document.get(), true);
  auto firstGradient = std::static_pointer_cast<tgfx::Gradient>(
      gradientBuild.binding.get<tgfx::FillStyle>(gradientFixture.firstFill)->colorSource());
  auto secondGradient = std::static_pointer_cast<tgfx::Gradient>(
      gradientBuild.binding.get<tgfx::FillStyle>(gradientFixture.secondFill)->colorSource());
  for (const auto& runtime : {firstGradient, secondGradient}) {
    EXPECT_EQ(runtime->colors()[0], pagx::ToTGFX(p3Red));
    EXPECT_EQ(runtime->colors()[1], tgfx::Color::Blue());
  }
  ASSERT_TRUE(gradientBuild.binding.apply(start, "color", p3Blue, 1));
  ASSERT_TRUE(gradientBuild.binding.read(start, "color", &readback));
  EXPECT_EQ(std::get<pagx::Color>(readback).colorSpace, pagx::ColorSpace::SRGB);
  for (const auto& runtime : {firstGradient, secondGradient}) {
    EXPECT_EQ(runtime->colors()[0], pagx::ToTGFX(p3Blue));
  }
  EXPECT_EQ(start->color, p3Red);
}

static std::shared_ptr<pagx::Data> MakeCachedResourcePNG(int width, int height) {
  tgfx::Bitmap bitmap(width, height, false, false);
  bitmap.clear();
  auto encoded = bitmap.encode(tgfx::EncodedFormat::PNG, 100);
  return encoded != nullptr ? pagx::Data::MakeWithCopy(encoded->bytes(), encoded->size()) : nullptr;
}

PAGX_TEST(PAGXRuntimeTest, SourceAllocationCommitKeepsLogicalQuotaAndReleasesStorage) {
  pagx::AllocationLimits limits = {};
  limits.maxGlyphs = 3;
  limits.maxWorkingBytes = 16;
  auto budget = std::make_shared<pagx::SourceAllocationBudget>(limits);
  {
    pagx::AllocationReservation glyphs(budget, pagx::AllocationKind::Glyphs);
    ASSERT_TRUE(glyphs.resize(3));
    ASSERT_TRUE(glyphs.resize(2));
    glyphs.commit();
    pagx::AllocationReservation storage(budget, pagx::AllocationKind::WorkingBytes);
    ASSERT_TRUE(storage.resize(8));
    storage.commit();
  }
  EXPECT_EQ(budget->remaining(pagx::AllocationKind::Glyphs), 1u);
  EXPECT_EQ(budget->remaining(pagx::AllocationKind::WorkingBytes), 16u);
  EXPECT_FALSE(budget->reserve(pagx::AllocationKind::Glyphs, 2));
  EXPECT_TRUE(budget->failed());
  size_t result = 42;
  EXPECT_FALSE(pagx::CheckedAllocationSize(std::numeric_limits<size_t>::max(), 2, &result));
  EXPECT_EQ(result, 42u);
}

PAGX_TEST(PAGXRuntimeTest, Base64AllocationIsCheckedBeforeExpansionAndRemainsCommitted) {
  pagx::AllocationLimits limits = {};
  limits.maxEncodedBytes = 1;
  limits.maxOutputBytes = 4;
  limits.maxWorkingBytes = 16;
  auto budget = std::make_shared<pagx::SourceAllocationBudget>(limits);
  {
    pagx::ScopedAllocationBudget scope(budget);
    auto decoded = pagx::Base64Decode("TQ==");
    ASSERT_NE(decoded, nullptr);
    EXPECT_EQ(decoded->size(), 1u);
    EXPECT_EQ(budget->remaining(pagx::AllocationKind::EncodedBytes), 0u);
    const uint8_t bytes[] = {'M'};
    EXPECT_EQ(pagx::Base64Encode(bytes, 1), "TQ==");
    EXPECT_EQ(budget->remaining(pagx::AllocationKind::OutputBytes), 0u);
    decoded = nullptr;
    EXPECT_EQ(budget->remaining(pagx::AllocationKind::WorkingBytes), 16u);
    EXPECT_TRUE(pagx::Base64Encode(bytes, 1).empty());
    EXPECT_TRUE(budget->failed());
  }
  auto prefix = pagx::DecodeBase64DataURIPrefix("data:application/octet-stream;base64,TWFu", 1);
  ASSERT_NE(prefix, nullptr);
  EXPECT_EQ(prefix->size(), 1u);
  EXPECT_EQ(prefix->bytes()[0], 'M');
}

PAGX_TEST_PRIVATE(PAGXRuntimeTest, ImageResourceCacheOwnsFiveStatesAndReusesPixelsAndURI) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(20, 20);
  auto* image = document->makeNode<pagx::Image>();
  image->data = MakeCachedResourcePNG(2, 2);
  ASSERT_NE(image->data, nullptr);
  auto budget = std::make_shared<pagx::SourceAllocationBudget>();
  auto cache = std::make_shared<pagx::ImageResourceCache>(budget);
  pagx::ImageResourceLimits limits = {};
  auto first = cache->resolve(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(first->state, pagx::ResourceState::Ready);
  ASSERT_NE(first->decodedCodec, nullptr);
  EXPECT_EQ(first->actualImage, first->decodedImage);
  auto remaining = budget->remaining(pagx::AllocationKind::Pixels);
  auto second = cache->resolve(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(second, first);
  EXPECT_EQ(budget->remaining(pagx::AllocationKind::Pixels), remaining);
  auto uri = cache->dataURI(first);
  ASSERT_NE(uri, nullptr);
  EXPECT_EQ(uri->find("data:image/png;base64,"), 0u);
  auto outputRemaining = budget->remaining(pagx::AllocationKind::OutputBytes);
  EXPECT_EQ(cache->dataURI(first), uri);
  EXPECT_EQ(budget->remaining(pagx::AllocationKind::OutputBytes), outputRemaining);
  image->data = MakeCachedResourcePNG(3, 2);
  auto replacement = cache->resolve(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(replacement->state, pagx::ResourceState::Ready);
  EXPECT_NE(replacement, first);
  EXPECT_EQ(replacement->width, 3);
  EXPECT_EQ(first->width, 2);
  auto* missing = document->makeNode<pagx::Image>();
  auto missingResult = cache->resolve(missing, pagx::ImageConsumer::BitmapGlyph, limits, nullptr);
  EXPECT_EQ(missingResult->state, pagx::ResourceState::Missing);
  EXPECT_EQ(cache->resolve(missing, pagx::ImageConsumer::BitmapGlyph, limits, nullptr),
            missingResult);
  auto* invalid = document->makeNode<pagx::Image>();
  invalid->data = pagx::Data::MakeWithCopy("bad", 3);
  auto invalidResult = cache->resolve(invalid, pagx::ImageConsumer::BitmapGlyph, limits, nullptr);
  EXPECT_EQ(invalidResult->state, pagx::ResourceState::Invalid);
  EXPECT_EQ(cache->resolve(invalid, pagx::ImageConsumer::BitmapGlyph, limits, nullptr),
            invalidResult);
  EXPECT_EQ(cache->resolve(nullptr, pagx::ImageConsumer::BitmapGlyph, limits, nullptr)->state,
            pagx::ResourceState::ValidEmpty);
  image->runtimeImage = pagx::MakeFrom(first->actualImage);
  // A non-texture runtime wrapper cannot be snapshotted without a locked context, so the authored
  // 3x2 bytes above stay authoritative and keep their original encoding. The encoded-only view is
  // cached separately from the decoded one a bake consumer would need.
  auto encodedOnly = cache->resolve(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(encodedOnly->state, pagx::ResourceState::Ready);
  EXPECT_NE(encodedOnly, replacement);
  EXPECT_EQ(encodedOnly->width, 3);
  EXPECT_EQ(encodedOnly->height, 2);
  EXPECT_EQ(encodedOnly->decodedImage, nullptr);
  ASSERT_NE(encodedOnly->encodedData, nullptr);
  auto encodedURI = cache->dataURI(encodedOnly);
  ASSERT_NE(encodedURI, nullptr);
  EXPECT_EQ(encodedURI->find("data:image/png;base64,"), 0u);
  EXPECT_EQ(cache->resolve(image, pagx::ImageConsumer::BitmapGlyph, limits, nullptr)->state,
            pagx::ResourceState::Ready);
      // clang-format on
  )
}

PAGX_TEST(PAGXRuntimeTest, SourceGlyphBudgetRejectsBeforeOwnedBlobOrLayoutAllocation) {
  auto document = pagx::PAGXDocument::Make(20, 20);
  auto* font = document->makeNode<pagx::Font>();
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->advance = 10;
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>();
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->glyphs = {1, 1};
  text->glyphRuns = {run};
  pagx::AllocationLimits limits = {};
  limits.maxGlyphs = 1;
  auto budget = std::make_shared<pagx::SourceAllocationBudget>(limits);
  {
    pagx::ScopedAllocationBudget scope(budget);
    pagx::GlyphRunRenderer::TypefaceCache fonts = {};
    auto result = pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I(), &fonts);
    EXPECT_EQ(result.status, pagx::TextLayoutStatus::Failed);
    EXPECT_EQ(result.textBlob, nullptr);
    EXPECT_TRUE(fonts.empty());
    EXPECT_TRUE(budget->failed());
  }
  auto layoutBudget = std::make_shared<pagx::SourceAllocationBudget>(limits);
  pagx::ScopedAllocationBudget scope(layoutBudget);
  document->fontConfig().registerFont(GetFallbackFontPaths().front(), 0, "BudgetFont", "Regular");
  pagx::LayoutContext context(&document->fontConfig());
  pagx::TextGlyphParams params = {};
  params.text = "AB";
  params.fontFamily = "BudgetFont";
  auto result = pagx::TextLayout::Layout({{text, params}}, {}, &context, false);
  EXPECT_EQ(result.status, pagx::TextLayoutStatus::Failed);
  EXPECT_TRUE(result.extractLayoutRuns(text).empty());
  EXPECT_TRUE(layoutBudget->failed());
}

PAGX_TEST(PAGXRuntimeTest, EffectSourcesRetainEveryActualNoiseCopyAndOmitMissingModes) {
  auto fixture = MakeResourceFanoutFixture();
  std::vector<pagx::NoiseStyle*> styles = {};
  std::vector<pagx::NoiseFilter*> filters = {};
  const pagx::NoiseMode modes[] = {pagx::NoiseMode::Mono, pagx::NoiseMode::Duo,
                                   pagx::NoiseMode::Multi};
  const pagx::RuntimeNoiseKind kinds[] = {pagx::RuntimeNoiseKind::Mono, pagx::RuntimeNoiseKind::Duo,
                                          pagx::RuntimeNoiseKind::Multi};
  for (size_t index = 0; index < 3; ++index) {
    auto* style = fixture.document->makeNode<pagx::NoiseStyle>();
    auto* filter = fixture.document->makeNode<pagx::NoiseFilter>();
    style->mode = modes[index];
    filter->mode = modes[index];
    style->size = 2;
    filter->size = 2;
    styles.push_back(style);
    filters.push_back(filter);
  }
  auto* omittedStyle = fixture.document->makeNode<pagx::NoiseStyle>();
  auto* omittedFilter = fixture.document->makeNode<pagx::NoiseFilter>();
  omittedStyle->size = 0;
  omittedFilter->size = 0;
  for (auto* layer : {fixture.firstLayer, fixture.secondLayer}) {
    layer->styles = {styles[0], omittedStyle, styles[1], styles[2]};
    layer->filters = {filters[0], omittedFilter, filters[1], filters[2]};
  }
  fixture.document->applyLayout();
  auto result = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
  ASSERT_EQ(result.effectSources.size(), 12u);
  ASSERT_EQ(result.noiseKinds.size(), 12u);
  for (auto* layer : {fixture.firstLayer, fixture.secondLayer}) {
    auto runtime = result.binding.get<tgfx::Layer>(layer);
    ASSERT_NE(runtime, nullptr);
    ASSERT_EQ(runtime->layerStyles().size(), 3u);
    ASSERT_EQ(runtime->filters().size(), 3u);
    for (size_t index = 0; index < 3; ++index) {
      EXPECT_EQ(result.effectSources.at(runtime->layerStyles()[index].get()), styles[index]);
      EXPECT_EQ(result.effectSources.at(runtime->filters()[index].get()), filters[index]);
      EXPECT_EQ(result.noiseKinds.at(runtime->layerStyles()[index].get()), kinds[index]);
      EXPECT_EQ(result.noiseKinds.at(runtime->filters()[index].get()), kinds[index]);
    }
  }
  for (auto* style : styles) {
    style->mode = pagx::NoiseMode::Multi;
  }
  for (auto* filter : filters) {
    filter->mode = pagx::NoiseMode::Mono;
  }
  auto first = result.binding.get<tgfx::Layer>(fixture.firstLayer);
  EXPECT_EQ(result.noiseKinds.at(first->layerStyles()[0].get()), pagx::RuntimeNoiseKind::Mono);
  EXPECT_EQ(result.noiseKinds.at(first->filters()[2].get()), pagx::RuntimeNoiseKind::Multi);
}

PAGX_TEST(PAGXRuntimeTest, ReachableInputIgnoresUnmountedExternalDefinitionsAndDetachedMasks) {
  auto document = pagx::PAGXDocument::Make(20, 20);
  auto unused = pagx::PAGXDocument::Make(20, 20);
  unused->errors.push_back("unused error");
  auto* definition = document->makeNode<pagx::Layer>();
  definition->externalDoc = unused;
  definition->compositionFilePath = "unused.pagx";
  auto* layer = document->makeNode<pagx::Layer>();
  auto* detached = document->makeNode<pagx::Layer>();
  auto* bad = document->makeNode<pagx::Path>();
  bad->data = document->makeNode<pagx::PathData>();
  bad->data->moveTo(std::numeric_limits<float>::infinity(), 0);
  detached->contents = {bad};
  layer->mask = detached;
  document->layers = {layer};
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  auto budget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  EXPECT_TRUE(pagx::ValidateReachableInput(document.get(), options, budget));
  EXPECT_FALSE(budget->failed());
  layer->children = {definition};
  auto mounted = std::make_shared<pagx::SVGExportBudget>(options.budget);
  EXPECT_FALSE(pagx::ValidateReachableInput(document.get(), options, mounted));
  EXPECT_TRUE(mounted->failed());
}

PAGX_TEST(PAGXRuntimeTest, ReachableInputIndexesMountedExternalContextAndRejectsAncestorCycle) {
  auto document = pagx::PAGXDocument::Make(20, 20);
  auto external = pagx::PAGXDocument::Make(20, 20);
  auto* content = external->makeNode<pagx::Layer>();
  external->layers = {content};
  auto* wrapper = document->makeNode<pagx::Composition>();
  wrapper->width = 20;
  wrapper->height = 20;
  wrapper->layers = external->layers;
  auto* slot = document->makeNode<pagx::Layer>();
  slot->composition = wrapper;
  slot->externalDoc = external;
  document->layers = {slot};
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  auto budget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  EXPECT_TRUE(pagx::ValidateReachableInput(document.get(), options, budget));
  content->children = {content};
  auto cycle = std::make_shared<pagx::SVGExportBudget>(options.budget);
  EXPECT_FALSE(pagx::ValidateReachableInput(document.get(), options, cycle));
  EXPECT_TRUE(cycle->failed());
}

PAGX_TEST(PAGXRuntimeTest, ReachableImageEventsUseSelectedScopesAndActualContentTicks) {
  struct ClockCase {
    bool slot;
    bool playing;
    pagx::Frame offset;
    pagx::LoopMode loop;
    const char* first;
    const char* last;
    bool success;
  };
  const ClockCase cases[] = {
      {false, false, -2, pagx::LoopMode::Loop, "first", "missing", true},
      {false, false, -2, pagx::LoopMode::Once, "first", "missing", false},
      {true, false, 0, pagx::LoopMode::Once, "first", "missing", true},
      {true, true, -1, pagx::LoopMode::Once, "missing", "last", true},
      {true, true, -2, pagx::LoopMode::Once, "first", "missing", false},
      {true, true, 0, pagx::LoopMode::Loop, "first", "missing", true},
      {true, true, 0, pagx::LoopMode::PingPong, "first", "missing", false},
  };
  for (const auto& item : cases) {
    auto document = pagx::PAGXDocument::Make(20, 20);
    auto* first = document->makeNode<pagx::Image>("first");
    auto* last = document->makeNode<pagx::Image>("last");
    first->data = MakeCachedResourcePNG(1, 1);
    last->data = MakeCachedResourcePNG(2, 1);
    auto* pattern = document->makeNode<pagx::ImagePattern>("pattern");
    pattern->image = first;
    auto* fill = document->makeNode<pagx::Fill>();
    fill->color = pattern;
    auto* content = document->makeNode<pagx::Layer>();
    content->contents = {fill};
    auto* animation = document->makeNode<pagx::Animation>("main");
    animation->duration = 2;
    animation->frameRate = 1;
    animation->loop = item.loop;
    auto* channel = AddRuntimeChannel(document.get(), animation, "pattern", "image",
                                      pagx::ImageRef{item.first});
    channel->keyframes.push_back({1, {"last"}, pagx::KeyframeInterpolationType::Hold, {}, {}});
    channel->keyframes.push_back({2, {item.last}, pagx::KeyframeInterpolationType::Hold, {}, {}});
    auto timeline = std::make_unique<pagx::AnimationTimeline>();
    timeline->animationId = "main";
    timeline->playing = item.playing;
    timeline->evaluationOffset = item.offset;
    if (item.slot) {
      auto* composition = document->makeNode<pagx::Composition>();
      composition->layers = {content};
      composition->animations = {animation};
      auto* slot = document->makeNode<pagx::Layer>();
      slot->composition = composition;
      slot->timelines.push_back(std::move(timeline));
      document->layers = {slot};
    } else {
      content->timelines.push_back(std::move(timeline));
      document->animations = {animation};
      document->layers = {content};
    }
    pagx::SVGExportOptions options = {};
    auto budget = std::make_shared<pagx::SVGExportBudget>(options.budget);
    auto resources = std::make_shared<pagx::ImageResourceCache>(
        std::make_shared<pagx::SourceAllocationBudget>());
    pagx::ScopedImageResourceCache resourceScope(resources, nullptr, document.get());
    EXPECT_EQ(pagx::ValidateReachableInput(document.get(), options, budget), item.success);
  }
  auto document = pagx::PAGXDocument::Make(20, 20);
  auto* layer = document->makeNode<pagx::Layer>();
  document->layers = {layer};
  auto* unused = document->makeNode<pagx::ImagePattern>("unmounted");
  unused->image = document->makeNode<pagx::Image>();
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 2;
  animation->frameRate = 1;
  AddRuntimeChannel(document.get(), animation, "unmounted", "image", pagx::ImageRef{"missing"});
  document->animations = {animation};
  pagx::SVGExportOptions options = {};
  auto budget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  EXPECT_TRUE(pagx::ValidateReachableInput(document.get(), options, budget));
}

PAGX_TEST(PAGXRuntimeTest, GlyphAttributeCopyIsRejectedBeforeStringAllocation) {
  auto document = pagx::PAGXDocument::Make(20, 20);
  auto* text = document->makeNode<pagx::Text>();
  text->text = "AB";
  pagx::AllocationLimits limits = {};
  limits.maxGlyphs = 1;
  auto budget = std::make_shared<pagx::SourceAllocationBudget>(limits);
  pagx::ScopedAllocationBudget scope(budget);
  auto params = pagx::MakeGlyphParams(text);
  EXPECT_FALSE(params.valid);
  EXPECT_TRUE(params.text.empty());
  EXPECT_EQ(params.storage, nullptr);
  EXPECT_TRUE(budget->failed());
  EXPECT_EQ(text->text, "AB");
}

struct RuntimeTextFixture {
  std::shared_ptr<pagx::PAGXDocument> document = nullptr;
  pagx::Layer* layer = nullptr;
  pagx::TextBox* box = nullptr;
  std::vector<pagx::Text*> texts = {};
  std::vector<pagx::Fill*> fills = {};
};

static RuntimeTextFixture MakeRuntimeTextFixture(bool boxed, bool empty) {
  RuntimeTextFixture fixture = {};
  fixture.document = pagx::PAGXDocument::Make(240, 100);
  fixture.document->fontConfig().registerFont(GetFallbackFontPaths().front(), 0, "RuntimeTextFont",
                                              "Regular");
  fixture.layer = fixture.document->makeNode<pagx::Layer>();
  std::vector<pagx::Element*> elements = {};
  for (size_t index = 0; index < 3; ++index) {
    auto* text = fixture.document->makeNode<pagx::Text>();
    text->fontFamily = "RuntimeTextFont";
    text->fontStyle = "Regular";
    text->fontSize = 20;
    text->position = {8, 16};
    text->text = empty ? "" : "Text";
    auto* fill = fixture.document->makeNode<pagx::Fill>();
    auto* color = fixture.document->makeNode<pagx::SolidColor>();
    color->color = {1, 0, 0, 1};
    fill->color = color;
    fixture.texts.push_back(text);
    fixture.fills.push_back(fill);
    elements.push_back(text);
    elements.push_back(fill);
  }
  if (boxed) {
    fixture.box = fixture.document->makeNode<pagx::TextBox>();
    fixture.box->width = 240;
    fixture.box->height = 100;
    fixture.box->elements = std::move(elements);
    fixture.layer->contents = {fixture.box};
  } else {
    fixture.layer->contents = std::move(elements);
  }
  fixture.document->layers = {fixture.layer};
  fixture.document->applyLayout();
  return fixture;
}

static std::vector<std::shared_ptr<tgfx::VectorElement>> RuntimeTextContents(
    const RuntimeTextFixture& fixture, const pagx::LayerBuildResult& build) {
  if (fixture.box != nullptr) {
    auto box = build.binding.get<tgfx::VectorGroup>(fixture.box);
    return box != nullptr ? box->elements() : std::vector<std::shared_ptr<tgfx::VectorElement>>{};
  }
  auto layer = build.binding.get<tgfx::VectorLayer>(fixture.layer);
  return layer != nullptr ? layer->contents() : std::vector<std::shared_ptr<tgfx::VectorElement>>{};
}

PAGX_TEST(PAGXRuntimeTest, RepeatedLayerTextTargetsDropOnlyStaleHolderEntries) {
  for (bool boxed : {false, true}) {
    for (bool empty : {false, true}) {
      auto fixture = MakeRuntimeTextFixture(boxed, empty);
      fixture.document->layers = {fixture.layer, fixture.layer};
      fixture.document->applyLayout();
      auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
      ASSERT_TRUE(build.textFailures.empty());
      ASSERT_EQ(build.root->children().size(), 2u);
      std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
      build.binding.collectTextHolders(holders);
      ASSERT_EQ(holders.size(), boxed ? 1u : 3u);
      std::shared_ptr<tgfx::Text> firstCopy = nullptr;
      if (!empty) {
        auto firstLayer = std::static_pointer_cast<tgfx::VectorLayer>(build.root->children()[0]);
        ASSERT_FALSE(firstLayer->contents().empty());
        if (boxed) {
          auto group = std::static_pointer_cast<tgfx::VectorGroup>(firstLayer->contents()[0]);
          ASSERT_FALSE(group->elements().empty());
          firstCopy = std::static_pointer_cast<tgfx::Text>(group->elements()[0]);
        } else {
          firstCopy = std::static_pointer_cast<tgfx::Text>(firstLayer->contents()[0]);
        }
        EXPECT_NE(firstCopy, build.binding.get<tgfx::Text>(fixture.texts[0]));
      }
      ASSERT_TRUE(build.binding.apply(fixture.texts[0], "text", std::string("Changed"), 1));
      for (const auto& holder : holders) {
        ASSERT_TRUE(holder->flush(&fixture.document->fontConfig()));
      }
      auto lastCopy = build.binding.get<tgfx::Text>(fixture.texts[0]);
      ASSERT_NE(lastCopy, nullptr);
      ASSERT_NE(lastCopy->textBlob(), nullptr);
      size_t glyphCount = 0;
      for (const auto& run : *lastCopy->textBlob()) {
        glyphCount += run.glyphCount;
      }
      EXPECT_EQ(glyphCount, 7u);
      if (firstCopy != nullptr) {
        glyphCount = 0;
        for (const auto& run : *firstCopy->textBlob()) {
          glyphCount += run.glyphCount;
        }
        EXPECT_EQ(glyphCount, 4u);
      }
      std::vector<pagx::RuntimeResourceEndpoint> endpoints = {};
      build.binding.collectResourceEndpoints(endpoints);
      ASSERT_FALSE(endpoints.empty());
      auto fill = build.binding.get<tgfx::FillStyle>(fixture.fills[0]);
      ASSERT_NE(fill, nullptr);
      auto replacement = std::make_unique<pagx::RuntimeTarget>();
      replacement->setObject(fill);
      ASSERT_NE(build.binding.setTarget(fixture.fills[0], std::move(replacement)), nullptr);
      for (const auto& endpoint : endpoints) {
        EXPECT_TRUE(
            build.binding.isResourceEndpoint(endpoint.node, endpoint.identity, endpoint.index));
      }
      std::vector<pagx::RuntimeResourceEndpoint> surviving = {};
      build.binding.collectResourceEndpoints(surviving);
      EXPECT_EQ(surviving.size(), endpoints.size());
      build.binding.remove(fixture.texts[0]);
      holders.clear();
      build.binding.collectTextHolders(holders);
      ASSERT_EQ(holders.size(), boxed ? 1u : 2u);
      for (const auto& holder : holders) {
        EXPECT_TRUE(holder->flush(&fixture.document->fontConfig()));
      }
    }
  }
}

PAGX_TEST(PAGXRuntimeTest, InitiallyEmptyTextsKeepPositionAndSourceOrder) {
  for (bool boxed : {false, true}) {
    auto fixture = MakeRuntimeTextFixture(boxed, true);
    auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
    ASSERT_TRUE(build.textFailures.empty());
    auto* first = fixture.texts[0];
    auto* target = build.binding.getTarget(first);
    ASSERT_NE(target, nullptr);
    ASSERT_EQ(target->rawObject(), nullptr);
    pagx::KeyValue readback = {};
    ASSERT_TRUE(build.binding.read(first, "x", &readback));
    EXPECT_FLOAT_EQ(std::get<float>(readback), first->renderPosition().x);
    ASSERT_TRUE(build.binding.apply(first, "x", 80.0f, 1));
    ASSERT_TRUE(build.binding.apply(first, "y", 60.0f, 1));
    ASSERT_TRUE(build.binding.apply(fixture.texts[2], "text", std::string("C"), 1));
    ASSERT_TRUE(build.binding.apply(fixture.texts[1], "text", std::string("B"), 1));
    std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
    build.binding.collectTextHolders(holders);
    ASSERT_EQ(holders.size(), boxed ? 1u : 3u);
    for (const auto& holder : holders) {
      ASSERT_TRUE(holder->flush(&fixture.document->fontConfig()));
    }
    ASSERT_EQ(build.binding.get<tgfx::Text>(first), nullptr);
    ASSERT_TRUE(build.binding.apply(first, "text", std::string("A"), 1));
    ASSERT_TRUE(build.binding.apply(first, "x", 120.0f, 0.5f));
    ASSERT_TRUE(build.binding.apply(first, "y", 100.0f, 0.5f));
    ASSERT_TRUE(build.binding.read(first, "x", &readback));
    EXPECT_FLOAT_EQ(std::get<float>(readback), 100);
    for (const auto& holder : holders) {
      ASSERT_TRUE(holder->flush(&fixture.document->fontConfig()));
    }
    auto firstText = build.binding.get<tgfx::Text>(first);
    ASSERT_NE(firstText, nullptr);
    EXPECT_EQ(build.binding.getTarget(first), target);
    EXPECT_EQ(firstText->position(), (tgfx::Point{100, 80}));
    auto contents = RuntimeTextContents(fixture, build);
    ASSERT_EQ(contents.size(), 6u);
    for (size_t index = 0; index < fixture.texts.size(); ++index) {
      EXPECT_EQ(contents[index * 2]->type(), tgfx::VectorElement::Type::Text);
      EXPECT_EQ(contents[index * 2 + 1]->type(), tgfx::VectorElement::Type::FillStyle);
      ASSERT_TRUE(build.binding.apply(fixture.texts[index], "text", std::string(""), 1));
    }
    for (const auto& holder : holders) {
      ASSERT_TRUE(holder->flush(&fixture.document->fontConfig()));
      EXPECT_EQ(holder->status(), pagx::TextLayoutStatus::ValidEmpty);
    }
    for (const auto* text : fixture.texts) {
      EXPECT_EQ(build.binding.get<tgfx::Text>(text)->textBlob(), nullptr);
      EXPECT_TRUE(text->text.empty());
      EXPECT_EQ(text->position, (pagx::Point{8, 16}));
    }
    ASSERT_TRUE(build.binding.apply(first, "text", std::string("Restored"), 1));
    for (const auto& holder : holders) {
      ASSERT_TRUE(holder->flush(&fixture.document->fontConfig()));
    }
    EXPECT_EQ(build.binding.get<tgfx::Text>(first), firstText);
    EXPECT_EQ(firstText->position(), (tgfx::Point{100, 80}));
    EXPECT_NE(firstText->textBlob(), nullptr);
    EXPECT_EQ(RuntimeTextContents(fixture, build), contents);
    EXPECT_FALSE(build.binding.apply(first, "x", std::string("bad"), 1));
    EXPECT_FALSE(build.binding.apply(first, "fontSize", std::numeric_limits<float>::infinity(), 1));
  }
}

PAGX_TEST(PAGXRuntimeTest, RefreshRemovesEmptyTextTargetsAndRebuildsInsertionOrder) {
  for (bool boxed : {false, true}) {
    auto fixture = MakeRuntimeTextFixture(boxed, true);
    auto build = pagx::LayerBuilder::BuildForRuntime(fixture.document.get(), true);
    std::vector<std::shared_ptr<pagx::TextHolder>> oldHolders = {};
    build.binding.collectTextHolders(oldHolders);
    auto* removed = fixture.texts[0];
    auto* elements = fixture.box != nullptr ? &fixture.box->elements : &fixture.layer->contents;
    *elements = {fixture.texts[1], fixture.fills[1], fixture.texts[2], fixture.fills[2]};
    fixture.document->applyLayout();
    ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(fixture.layer, &build.binding,
                                                        fixture.document.get()));
    EXPECT_FALSE(build.binding.contains(removed));
    EXPECT_FALSE(build.binding.apply(removed, "text", std::string("Removed"), 1));
    for (const auto& holder : oldHolders) {
      EXPECT_TRUE(holder->flush(&fixture.document->fontConfig()));
    }
    ASSERT_TRUE(build.binding.apply(fixture.texts[2], "text", std::string("C"), 1));
    ASSERT_TRUE(build.binding.apply(fixture.texts[1], "text", std::string("B"), 1));
    std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
    build.binding.collectTextHolders(holders);
    ASSERT_EQ(holders.size(), boxed ? 1u : 2u);
    for (const auto& holder : holders) {
      ASSERT_TRUE(holder->flush(&fixture.document->fontConfig()));
    }
    auto contents = RuntimeTextContents(fixture, build);
    ASSERT_EQ(contents.size(), 4u);
    EXPECT_EQ(contents[0]->type(), tgfx::VectorElement::Type::Text);
    EXPECT_EQ(contents[1]->type(), tgfx::VectorElement::Type::FillStyle);
    EXPECT_EQ(contents[2]->type(), tgfx::VectorElement::Type::Text);
    EXPECT_EQ(contents[3]->type(), tgfx::VectorElement::Type::FillStyle);
    build.binding.remove(fixture.layer);
    EXPECT_FALSE(build.binding.contains(fixture.texts[1]));
    EXPECT_FALSE(build.binding.contains(fixture.texts[2]));
  }
}

PAGX_TEST_PRIVATE(PAGXRuntimeTest, TextHolderFailureIsAtomicPersistentAndRecoverable) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto fixture = MakeRuntimeTextFixture(true, false);
  auto scene = pagx::PAGScene::Make(fixture.document);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_NE(binding, nullptr);
  std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
  binding->collectTextHolders(holders);
  ASSERT_EQ(holders.size(), 1u);
  auto holder = holders[0];
  std::vector<std::shared_ptr<tgfx::Text>> texts = {};
  for (const auto* node : fixture.texts) {
    auto text = binding->get<tgfx::Text>(node);
    ASSERT_NE(text, nullptr);
    ASSERT_NE(text->textBlob(), nullptr);
    texts.push_back(text);
  }
  ASSERT_TRUE(binding->apply(fixture.texts[0], "x", 55.0f, 1));
  ASSERT_TRUE(binding->apply(fixture.texts[0], "y", 65.0f, 1));
  ASSERT_TRUE(binding->apply(fixture.texts[0], "fontSize", 24.0f, 1));
  auto savedInverse = holder->entries.back().inverseMatrix;
  holder->entries.back().inverseMatrix.setScaleX(std::numeric_limits<float>::infinity());
  EXPECT_FALSE(scene->flushTextHolders());
  EXPECT_EQ(holder->status(), pagx::TextLayoutStatus::Failed);
  EXPECT_EQ(holder->failedNode(), fixture.texts.back());
  ASSERT_NE(holder->failureReason(), nullptr);
  EXPECT_STREQ(holder->failureReason(), "text-blob-failed");
  for (const auto& text : texts) {
    EXPECT_EQ(text->textBlob(), nullptr);
  }
  EXPECT_FALSE(holder->isDirty());
  EXPECT_TRUE(scene->hasContentChanged());
  EXPECT_FALSE(scene->flushTextHolders());
  auto surface = pagx::PAGSurface::MakeOffscreen(240, 100);
  ASSERT_NE(surface, nullptr);
  EXPECT_FALSE(scene->draw(surface));
  holder->entries.back().inverseMatrix = savedInverse;
  ASSERT_TRUE(binding->apply(fixture.texts[0], "fontSize", 25.0f, 1));
  ASSERT_TRUE(scene->flushTextHolders());
  EXPECT_EQ(holder->status(), pagx::TextLayoutStatus::Ready);
  EXPECT_EQ(holder->failureReason(), nullptr);
  for (size_t index = 0; index < texts.size(); ++index) {
    EXPECT_EQ(binding->get<tgfx::Text>(fixture.texts[index]), texts[index]);
    EXPECT_NE(texts[index]->textBlob(), nullptr);
  }
  EXPECT_EQ(texts[0]->position(), (tgfx::Point{55, 65}));
  EXPECT_FLOAT_EQ(fixture.texts[0]->fontSize, 20);
  holder->params.textScale = std::numeric_limits<float>::infinity();
  ASSERT_TRUE(binding->apply(fixture.texts[0], "fontSize", 26.0f, 1));
  EXPECT_FALSE(scene->flushTextHolders());
  EXPECT_STREQ(holder->failureReason(), "text-layout-failed");
  holder->params.textScale = 1;
  ASSERT_TRUE(binding->apply(fixture.texts[0], "fontSize", 27.0f, 1));
  EXPECT_TRUE(scene->flushTextHolders());
      // clang-format on
  )
}

static size_t RuntimeTextGlyphCount(const std::shared_ptr<tgfx::Text>& text) {
  size_t count = 0;
  if (text != nullptr && text->textBlob() != nullptr) {
    for (const auto& run : *text->textBlob()) {
      count += run.glyphCount;
    }
  }
  return count;
}

PAGX_TEST_PRIVATE(PAGXRuntimeTest, ModifierTextBoxSharesResolvedLayoutAndHiddenState) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  for (bool grouped : {false, true}) {
    auto document = pagx::PAGXDocument::Make(300, 200);
    document->fontConfig().registerFont(GetFallbackFontPaths().front(), 0, "RuntimeTextFont",
                                        "Regular");
    auto* layer = document->makeNode<pagx::Layer>();
    layer->width = 300;
    layer->height = 200;
    auto* box = document->makeNode<pagx::TextBox>();
    box->width = 100;
    box->height = 60;
    box->left = 20;
    box->right = 30;
    box->top = 10;
    box->bottom = 20;
    box->padding = {10, 10, 10, 10};
    box->lineHeight = 20;
    box->overflow = pagx::Overflow::Hidden;
    auto* first = document->makeNode<pagx::Text>();
    auto* second = document->makeNode<pagx::Text>();
    first->text = "A\n";
    second->text = "B\nC";
    for (auto* text : {first, second}) {
      text->fontFamily = "RuntimeTextFont";
      text->fontStyle = "Regular";
      text->fontSize = 20;
    }
    auto* fill = document->makeNode<pagx::Fill>();
    std::vector<pagx::Element*> elements = {first, second, fill, box};
    if (grouped) {
      auto* group = document->makeNode<pagx::Group>();
      group->width = 300;
      group->height = 200;
      group->elements = elements;
      layer->contents = {group};
    } else {
      layer->contents = elements;
    }
    document->layers = {layer};
    document->applyLayout();
    auto params = pagx::MakeTextBoxParams(box);
    EXPECT_FLOAT_EQ(params.boxWidth, 230);
    EXPECT_FLOAT_EQ(params.boxHeight, 150);
    EXPECT_FLOAT_EQ(box->width, 100);
    EXPECT_FLOAT_EQ(box->height, 60);
    auto build = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
    ASSERT_TRUE(build.textFailures.empty());
    std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
    build.binding.collectTextHolders(holders);
    ASSERT_EQ(holders.size(), 1u);
    EXPECT_FLOAT_EQ(holders[0]->params.boxWidth, 230);
    EXPECT_FLOAT_EQ(holders[0]->params.boxHeight, 150);
    EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(first)), 1u);
    EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(second)), 2u);
    ASSERT_TRUE(build.binding.apply(first, "text", std::string("A\nB\nC\nD\n"), 1));
    ASSERT_TRUE(build.binding.apply(second, "text", std::string("E"), 1));
    ASSERT_TRUE(holders[0]->flush(&document->fontConfig()));
    EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(first)), 4u);
    EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(second)), 1u);
    EXPECT_EQ(first->text, "A\n");
    box->top = 170;
    box->bottom = 30;
    document->applyLayout();
    auto hiddenBuild = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
    ASSERT_TRUE(hiddenBuild.textFailures.empty());
    EXPECT_EQ(first->glyphData()->layoutStatus, pagx::TextLayoutStatus::ValidEmpty);
    EXPECT_EQ(second->glyphData()->layoutStatus, pagx::TextLayoutStatus::ValidEmpty);
    EXPECT_EQ(RuntimeTextGlyphCount(hiddenBuild.binding.get<tgfx::Text>(first)), 0u);
    EXPECT_EQ(RuntimeTextGlyphCount(hiddenBuild.binding.get<tgfx::Text>(second)), 0u);
    holders.clear();
    hiddenBuild.binding.collectTextHolders(holders);
    ASSERT_EQ(holders.size(), 1u);
    EXPECT_FLOAT_EQ(holders[0]->params.boxHeight, 0);
    ASSERT_TRUE(hiddenBuild.binding.apply(first, "text", std::string("Cannot reappear"), 1));
    ASSERT_TRUE(holders[0]->flush(&document->fontConfig()));
    EXPECT_EQ(holders[0]->status(), pagx::TextLayoutStatus::ValidEmpty);
    EXPECT_EQ(RuntimeTextGlyphCount(hiddenBuild.binding.get<tgfx::Text>(first)), 0u);
  }
                      // clang-format on
  )
}

PAGX_TEST_PRIVATE(PAGXRuntimeTest, ModifierTextBoxDoesNotCaptureNestedLayoutScopes) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(300, 100);
  document->fontConfig().registerFont(GetFallbackFontPaths().front(), 0, "RuntimeTextFont",
                                      "Regular");
  auto* layer = document->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 100;
  auto* outer = document->makeNode<pagx::Text>();
  auto* inner = document->makeNode<pagx::Text>();
  auto* contained = document->makeNode<pagx::Text>();
  outer->text = "Outer";
  inner->text = "Inner";
  contained->text = "Box";
  for (auto* text : {outer, inner, contained}) {
    text->fontFamily = "RuntimeTextFont";
    text->fontStyle = "Regular";
    text->fontSize = 20;
  }
  auto* hidden = document->makeNode<pagx::TextBox>();
  hidden->width = 100;
  hidden->height = 0;
  hidden->overflow = pagx::Overflow::Hidden;
  auto* local = document->makeNode<pagx::TextBox>();
  local->width = 100;
  local->height = 40;
  local->lineHeight = 20;
  auto* group = document->makeNode<pagx::Group>();
  group->width = 100;
  group->height = 40;
  group->elements = {inner, local};
  auto* container = document->makeNode<pagx::TextBox>();
  container->width = 100;
  container->height = 40;
  container->lineHeight = 20;
  container->elements = {contained};
  layer->contents = {outer, hidden, group, container};
  document->layers = {layer};
  document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  ASSERT_TRUE(build.textFailures.empty());
  EXPECT_EQ(outer->glyphData()->layoutStatus, pagx::TextLayoutStatus::ValidEmpty);
  EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(outer)), 0u);
  EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(inner)), 5u);
  EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(contained)), 3u);
  std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
  build.binding.collectTextHolders(holders);
  ASSERT_EQ(holders.size(), 3u);
  ASSERT_TRUE(build.binding.apply(inner, "text", std::string("Local"), 1));
  for (const auto& holder : holders) {
    EXPECT_TRUE(holder->flush(&document->fontConfig()));
  }
  EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(outer)), 0u);
  EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(inner)), 5u);
  EXPECT_EQ(RuntimeTextGlyphCount(build.binding.get<tgfx::Text>(contained)), 3u);
      // clang-format on
  )
}

PAGX_TEST_PRIVATE(PAGXRuntimeTest, ShapingRejectsFailedFallbackRunWithoutPartialGlyphs) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  pagx::FontConfig config = {};
  config.addFallbackFont(GetFallbackFontPaths().front(), 0);
  pagx::LayoutContext context(&config);
  context.systemFallbacksLoaded = true;
  tgfx::Font primary(nullptr, 20);
  auto good = pagx::TextShaper::Shape("A", primary, context);
  ASSERT_TRUE(good.success);
  ASSERT_FALSE(good.glyphs.empty());
  auto failed = pagx::TextShaper::Shape(std::string("A") + "\xCD\xB8", primary, context);
  EXPECT_FALSE(failed.success);
  EXPECT_TRUE(failed.glyphs.empty());
  auto empty = pagx::TextShaper::Shape("", primary, context);
  EXPECT_TRUE(empty.success);
  EXPECT_TRUE(empty.glyphs.empty());
      // clang-format on
  )
}

PAGX_TEST(PAGXRuntimeTest, TextLayoutDistinguishesHiddenEmptyMissingAndFailed) {
  auto fixture = MakeRuntimeTextFixture(false, false);
  auto* text = fixture.texts[0];
  auto* other = fixture.document->makeNode<pagx::Text>();
  pagx::LayoutContext context(&fixture.document->fontConfig());
  pagx::TextLayoutParams params = {};
  params.boxWidth = 240;
  params.boxHeight = 0;
  params.lineHeight = 20;
  params.overflow = pagx::Overflow::Hidden;
  auto glyph = pagx::MakeGlyphParams(text);
  auto hidden = pagx::TextLayout::Layout({{text, glyph}}, params, &context, false);
  EXPECT_EQ(hidden.status, pagx::TextLayoutStatus::ValidEmpty);
  EXPECT_EQ(hidden.getTextStatus(text), pagx::TextLayoutStatus::ValidEmpty);
  EXPECT_EQ(hidden.getTextStatus(other), pagx::TextLayoutStatus::Uninitialized);
  EXPECT_TRUE(hidden.extractLayoutRuns(text).empty());
  auto missing = pagx::TextLayout::Layout({{text, glyph}}, params, nullptr, false);
  EXPECT_EQ(missing.status, pagx::TextLayoutStatus::Failed);
  EXPECT_EQ(missing.failedText, text);
  glyph.fontSize = std::numeric_limits<float>::infinity();
  auto failed = pagx::TextLayout::Layout({{text, glyph}}, params, &context, false);
  EXPECT_EQ(failed.status, pagx::TextLayoutStatus::Failed);
  EXPECT_EQ(failed.failedText, text);
  EXPECT_FLOAT_EQ(text->fontSize, 20);
}

PAGX_TEST_PRIVATE(PAGXRuntimeTest, InitialBlobFailureCannotBecomeValidEmptyOrUseOldCache) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = document->makeNode<pagx::Font>();
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L20 0 L20 20 Z");
  font->glyphs = {glyph, nullptr};
  auto* text = document->makeNode<pagx::Text>();
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->glyphs = {1};
  text->glyphRuns = {run};
  auto* layer = document->makeNode<pagx::Layer>();
  layer->contents = {text};
  document->layers = {layer};
  document->applyLayout();
  for (bool exportSession : {false, true}) {
    auto build = pagx::LayerBuilder::BuildForRuntime(document.get(), exportSession);
    ASSERT_EQ(build.textFailures.size(), 1u);
    EXPECT_EQ(build.textFailures[0].node, text);
    EXPECT_STREQ(build.textFailures[0].reason, "text-blob-failed");
    EXPECT_EQ(build.binding.get<tgfx::Text>(text), nullptr);
    std::vector<std::shared_ptr<pagx::TextHolder>> holders = {};
    build.binding.collectTextHolders(holders);
    ASSERT_EQ(holders.size(), 1u);
    EXPECT_FALSE(holders[0]->flush(&document->fontConfig()));
    EXPECT_EQ(holders[0]->status(), pagx::TextLayoutStatus::Failed);
    EXPECT_EQ(pagx::LayerBuilder::Build(document.get(), exportSession), nullptr);
    EXPECT_EQ(pagx::LayerBuilder::BuildWithMap(document.get(), exportSession).root, nullptr);
  }
  EXPECT_EQ(text->glyphData()->textBlob, nullptr);
      // clang-format on
  )
}

}  // namespace pag
