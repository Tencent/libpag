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

#include <limits>
#include "pagx/PAGAnimation.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/Drawable.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/tgfx.h"
#include "pagx/utils/Base64.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Gradient.h"
#include "tgfx/layers/vectors/ImagePattern.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/TextSelector.h"
#include "utils/Baseline.h"
#include "utils/TestUtils.h"

#ifdef TGFX_USE_OPENGL
#if defined(PAG_USE_SWIFTSHADER) || defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#else
#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif
#include <OpenGL/gl3.h>
#endif
#endif  // TGFX_USE_OPENGL

namespace pag {

/**
 * Test case: PAGScene registers itself with the source document on creation and unregisters on
 * destruction.
 */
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

/**
 * Test case: PAGScene timeline lookup by name and identity sharing.
 */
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
 * Test case: EvaluateKeyframeSegment evaluates a single keyframe pair at the boundary and mid
 * point for each interpolation mode. Hold/None returns the left value, Linear returns exact lerp,
 * and Bezier returns the eased lerp (verified against a known control curve).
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
  left.interpolation = pagx::KeyframeInterpolationType::None;
  EXPECT_FLOAT_EQ(eval(), 10.0f);

  // Linear: exact lerp — midpoint yields 25.0.
  left.interpolation = pagx::KeyframeInterpolationType::Linear;
  EXPECT_FLOAT_EQ(eval(), 25.0f);

  // Bezier with identity curve (control points on diagonal) behaves like linear.
  left.interpolation = pagx::KeyframeInterpolationType::Bezier;
  left.bezierOut = {0.5f, 0.5f};
  right.bezierIn = {0.5f, 0.5f};
  EXPECT_FLOAT_EQ(eval(), 25.0f);
}

/**
 * Test case: EvaluateKeyframeSegment handles Hold semantics for discrete value types — bool, int,
 * string, and ImageRef — always returning the left value regardless of interp or rawT.
 */
PAGX_TEST(PAGXRuntimeTest, EvaluateKeyframeSegmentDiscreteTypes) {
  pagx::KeyValue leftBool = true;
  pagx::KeyValue rightBool = false;
  pagx::KeyValue result = pagx::EvaluateKeyframeSegment(leftBool, rightBool, 0.5,
                                                        pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<bool>(result), true);

  pagx::KeyValue leftInt = 42;
  pagx::KeyValue rightInt = 99;
  result = pagx::EvaluateKeyframeSegment(leftInt, rightInt, 0.5,
                                         pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<int>(result), 42);

  pagx::KeyValue leftStr = std::string("hello");
  pagx::KeyValue rightStr = std::string("world");
  result = pagx::EvaluateKeyframeSegment(leftStr, rightStr, 0.5,
                                         pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(std::get<std::string>(result), "hello");

  pagx::KeyValue leftImg = pagx::ImageRef{"img_a"};
  pagx::KeyValue rightImg = pagx::ImageRef{"img_b"};
  result = pagx::EvaluateKeyframeSegment(leftImg, rightImg, 0.5,
                                         pagx::KeyframeInterpolationType::Linear);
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
PAGX_TEST(PAGXRuntimeTest, SharedImagePatternFanoutAndReadback) {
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
}

/**
 * Session-local runtime builders leave authored text/font nodes unchanged, while ordinary runtime
 * builds preserve the node-cache contract required by live scene refresh.
 */
PAGX_TEST(PAGXRuntimeTest, RuntimeExportBuildKeepsTextProductsLocal) {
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
  animation->frameRate = std::numeric_limits<float>::infinity();
  EXPECT_FALSE(pagx::AnimationDurationUs(animation, &unchanged));
  animation->frameRate = std::numeric_limits<float>::quiet_NaN();
  EXPECT_FALSE(pagx::AnimationDurationUs(animation, &unchanged));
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
PAGX_TEST(PAGXRuntimeTest, PrivateAnimationEvaluationMatchesLivePlayback) {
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
}

/**
 * ImageRef values resolve against the owning document, consume supplied runtime images and update
 * all real pattern instances without writing decoded products back into template resources.
 */
PAGX_TEST(PAGXRuntimeTest, AnimationImageRefMaterializesRuntimePayload) {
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
}

/**
 * Dynamic point targets reject overflowing indices, inconsistent verb arrays and incorrect value
 * types before changing the actual runtime geometry.
 */
PAGX_TEST(PAGXRuntimeTest, RuntimePathPointWriterChecksPayloadAndStructure) {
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
}

/**
 * Invalid nested clocks are reported and never spawned with a fabricated zero evaluation offset.
 * Valid negative offsets retain the same signed conversion used by the shared animation oracle.
 */
PAGX_TEST(PAGXRuntimeTest, NestedAnimationSpawnRejectsInvalidClock) {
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
  EXPECT_TRUE(composition->timelines.empty());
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
PAGX_TEST(PAGXRuntimeTest, LayoutGlyphBudgetUsesActualRuns) {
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
}

/**
 * Prepared selector dependencies retain the authored selector identity instead of an incidental
 * runtime pointer, including when the owning layer is rebuilt in place.
 */
PAGX_TEST(PAGXRuntimeTest, TextSelectorKeepsAuthoredSourceTag) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* modifier = document->makeNode<pagx::TextModifier>();
  auto* selector = document->makeNode<pagx::RangeSelector>();
  modifier->selectors = {selector};
  layer->contents = {modifier};
  document->layers = {layer};
  document->applyLayout();
  auto build = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
  auto runtime = build.binding.get<tgfx::RangeSelector>(selector);
  ASSERT_NE(runtime, nullptr);
  EXPECT_EQ(runtime->sourceTag(), selector);
  ASSERT_TRUE(pagx::LayerBuilder::RefreshLayerInPlace(layer, &build.binding, document.get()));
  auto refreshed = build.binding.get<tgfx::RangeSelector>(selector);
  ASSERT_NE(refreshed, nullptr);
  EXPECT_NE(refreshed, runtime);
  EXPECT_EQ(refreshed->sourceTag(), selector);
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

}  // namespace pag
