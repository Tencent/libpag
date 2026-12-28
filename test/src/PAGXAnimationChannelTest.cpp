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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>
#include "base/PAGTest.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGExporter.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/runtime/PlaybackController.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/layers/Layer.h"
#include "utils/ProjectPath.h"
#include "utils/TestDir.h"

namespace pag {

namespace {

constexpr int64_t OneSecond = 1000000;
constexpr int64_t MidPoint = 500000;
constexpr float Pi = 3.14159265358979f;

struct FloatCase {
  const char* target;
  const char* channel;
  float start;
  float end;
};

struct ColorCase {
  const char* target;
  const char* channel;
  pagx::Color start;
  pagx::Color end;
};

// Channels of the elements inside a layer, as the samples author them. Every channel starts at the
// static attribute value of its element and runs linearly to the end value over one second.
const FloatCase ElementFloatCases[] = {
    {"slideX", "position.x", 0, 50},
    {"slideY", "position.y", 0, 40},
    {"turn", "rotation", 0, 90},
    {"widen", "scale.x", 1, 2},
    {"flatten", "scale.y", 1, 0.5f},
    {"growWidth", "size.width", 40, 80},
    {"growWidth", "position.x", 20, 40},
    {"growHeight", "size.height", 40, 80},
    {"growHeight", "position.y", 20, 40},
    {"rounded", "roundness", 0, 20},
    {"outline", "width", 1, 9},
    {"trim", "start", 0, 0.25f},
    {"trim", "end", 1, 0.5f},
    {"clipRect", "size.width", 40, 80},
    {"clipRect", "position.x", 20, 40},
    {"unit", "weight", 1, 0},
    {"blur", "blurX", 0, 8},
    {"blur", "blurY", 0, 6},
    {"dropShadow", "offsetX", 0, 6},
    {"dropShadow", "offsetY", 0, 4},
    {"dropShadow", "blurX", 0, 8},
    {"dropShadow", "blurY", 0, 6},
    {"innerShadow", "offsetX", 0, 6},
    {"innerShadow", "offsetY", 0, 4},
    {"innerShadow", "blurX", 0, 8},
    {"innerShadow", "blurY", 0, 6},
    {"spreadShadow", "spread", 10, 50},
    {"innerShadowFilter", "offsetX", 0, 6},
    {"innerShadowFilter", "offsetY", 0, 4},
    {"innerShadowFilter", "blurX", 0, 8},
    {"innerShadowFilter", "blurY", 0, 6},
    {"backdrop", "blurX", 0, 10},
    {"backdrop", "blurY", 0, 8},
    {"glass", "refraction", 80, 40},
    {"glass", "depth", 20, 40},
    {"glass", "frost", 5, 25},
    {"glass", "dispersion", 50, 10},
    {"glass", "splay", 0, 50},
    {"glass", "lightAngle", 45, -45},
    {"glass", "lightIntensity", 80, 20},
    {"monoNoise", "size", 4, 8},
    {"monoNoise", "density", 0.5f, 0.9f},
    {"multiNoise", "opacity", 0.15f, 0.6f},
};

const pagx::Color Black = {0, 0, 0, 1};
const pagx::Color White = {1, 1, 1, 1};
const pagx::Color Red = {1, 0, 0, 1};
const pagx::Color Green = {0, 1, 0, 1};
const pagx::Color Blue = {0, 0, 1, 1};

const ColorCase ElementColorCases[] = {
    {"tint", "color", Red, Blue},
    {"outline", "color", Black, Green},
    {"dropShadow", "color", Black, Red},
    {"innerShadow", "color", Black, Blue},
    {"innerShadowFilter", "color", Black, Green},
    {"monoNoise", "color", Black, Red},
    {"duoNoise", "firstColor", Black, Red},
    {"duoNoise", "secondColor", White, Blue},
};

struct SampleScene {
  std::shared_ptr<pagx::PAGXDocument> document = nullptr;
  std::shared_ptr<pagx::PAGScene> scene = nullptr;
  std::shared_ptr<pagx::PAGAnimation> animation = nullptr;
};

std::string SamplePath(const std::string& name) {
  return ProjectPath::Absolute("resources/pagx/animation_channels/" + name);
}

std::string OutputPath(const std::string& name) {
  auto dir = TestDir::GetRoot() + "/out/PAGXAnimationChannelTest";
  std::filesystem::create_directories(dir);
  return dir + "/" + name;
}

std::shared_ptr<pagx::PAGXDocument> LoadSample(const std::string& name) {
  auto document = pagx::PAGXImporter::FromFile(SamplePath(name));
  if (document == nullptr) {
    return nullptr;
  }
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath, 0);
  pagx::FontConfig fontConfig = {};
  if (typeface != nullptr) {
    fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  }
  document->applyLayout(&fontConfig);
  return document;
}

// Exports the sample to a PAG binary and decodes it again, the way an asset reaches the mobile
// runtime.
std::shared_ptr<pagx::PAGXDocument> LoadSampleThroughPAG(const std::string& name) {
  auto document = LoadSample(name);
  if (document == nullptr) {
    return nullptr;
  }
  auto pagPath = OutputPath(name + ".pag");
  auto exportResult = pagx::PAGExporter::ExportToPAG(document, pagPath);
  if (!exportResult.success) {
    return nullptr;
  }
  pagx::PAGImportResult importResult = {};
  return pagx::PAGImporter::LoadFromPAG(pagPath, &importResult);
}

SampleScene MakeScene(std::shared_ptr<pagx::PAGXDocument> document) {
  SampleScene sample = {};
  if (document == nullptr) {
    return sample;
  }
  sample.document = document;
  sample.scene = pagx::PAGScene::Make(document);
  if (sample.scene != nullptr) {
    sample.animation =
        std::static_pointer_cast<pagx::PAGAnimation>(sample.scene->getDefaultTimeline());
  }
  return sample;
}

void SeekTo(const SampleScene& sample, int64_t time) {
  sample.animation->setCurrentTime(time);
  sample.animation->apply();
}

testing::AssertionResult ReadValue(const SampleScene& sample, const std::string& target,
                                   const std::string& channel, pagx::KeyValue* value) {
  auto node = sample.document->findNode(target);
  if (node == nullptr) {
    return testing::AssertionFailure() << target << " is missing";
  }
  if (!sample.scene->mutableBinding()->read(node, channel, value)) {
    return testing::AssertionFailure() << target << "." << channel << " has no runtime value";
  }
  return testing::AssertionSuccess();
}

testing::AssertionResult FloatAt(const SampleScene& sample, const FloatCase& item, float expected,
                                 float tolerance) {
  pagx::KeyValue value = {};
  auto result = ReadValue(sample, item.target, item.channel, &value);
  if (!result) {
    return result;
  }
  auto number = std::get_if<float>(&value);
  if (number == nullptr) {
    return testing::AssertionFailure() << item.target << "." << item.channel << " is not a float";
  }
  if (std::fabs(*number - expected) > tolerance) {
    return testing::AssertionFailure()
           << item.target << "." << item.channel << " is " << *number << ", expected " << expected;
  }
  return testing::AssertionSuccess();
}

testing::AssertionResult ColorAt(const SampleScene& sample, const ColorCase& item,
                                 const pagx::Color& expected, float tolerance) {
  pagx::KeyValue value = {};
  auto result = ReadValue(sample, item.target, item.channel, &value);
  if (!result) {
    return result;
  }
  auto color = std::get_if<pagx::Color>(&value);
  if (color == nullptr) {
    return testing::AssertionFailure() << item.target << "." << item.channel << " is not a color";
  }
  if (std::fabs(color->red - expected.red) > tolerance ||
      std::fabs(color->green - expected.green) > tolerance ||
      std::fabs(color->blue - expected.blue) > tolerance ||
      std::fabs(color->alpha - expected.alpha) > tolerance) {
    return testing::AssertionFailure()
           << item.target << "." << item.channel << " is (" << color->red << ", " << color->green
           << ", " << color->blue << ", " << color->alpha << "), expected (" << expected.red << ", "
           << expected.green << ", " << expected.blue << ", " << expected.alpha << ")";
  }
  return testing::AssertionSuccess();
}

pagx::Color MixColor(const pagx::Color& start, const pagx::Color& end) {
  return {(start.red + end.red) / 2, (start.green + end.green) / 2, (start.blue + end.blue) / 2,
          (start.alpha + end.alpha) / 2};
}

void CheckElementChannels(const SampleScene& sample) {
  SeekTo(sample, 0);
  for (const auto& item : ElementFloatCases) {
    EXPECT_TRUE(FloatAt(sample, item, item.start, 0));
  }
  for (const auto& item : ElementColorCases) {
    EXPECT_TRUE(ColorAt(sample, item, item.start, 0));
  }
  SeekTo(sample, MidPoint);
  for (const auto& item : ElementFloatCases) {
    auto tolerance = std::fabs(item.end - item.start) * 0.001f;
    EXPECT_TRUE(FloatAt(sample, item, (item.start + item.end) / 2, tolerance));
  }
  for (const auto& item : ElementColorCases) {
    EXPECT_TRUE(ColorAt(sample, item, MixColor(item.start, item.end), 0.01f));
  }
  SeekTo(sample, OneSecond);
  for (const auto& item : ElementFloatCases) {
    EXPECT_TRUE(FloatAt(sample, item, item.end, 0));
  }
  for (const auto& item : ElementColorCases) {
    EXPECT_TRUE(ColorAt(sample, item, item.end, 0));
  }
}

std::shared_ptr<tgfx::Layer> RuntimeLayer(const SampleScene& sample, const std::string& id) {
  auto node = sample.document->findNode(id);
  if (node == nullptr) {
    return nullptr;
  }
  return sample.scene->mutableBinding()->get<tgfx::Layer>(node);
}

float RotationOf(const tgfx::Matrix& matrix) {
  return std::atan2(matrix.getSkewY(), matrix.getScaleX()) * 180.0f / Pi;
}

// The layer transform channels at one moment, read back from the runtime layers.
struct LayerPose {
  float moveX = 0;
  float moveY = 0;
  float spin = 0;
  float stretchX = 0;
  float stretchY = 0;
  float pivotX = 0;
  float pivotY = 0;
  float fade = 0;
  bool blink = false;
  float pose3D = 0;
};

testing::AssertionResult ReadLayerPose(const SampleScene& sample, LayerPose* pose) {
  const char* ids[] = {"moveX",  "moveY",  "spin", "spinLegacy", "stretchX", "stretchY",
                       "pivotX", "pivotY", "fade", "blink",      "pose3D"};
  for (auto id : ids) {
    if (RuntimeLayer(sample, id) == nullptr) {
      return testing::AssertionFailure() << id << " has no runtime layer";
    }
  }
  pose->moveX = RuntimeLayer(sample, "moveX")->matrix().getTranslateX();
  pose->moveY = RuntimeLayer(sample, "moveY")->matrix().getTranslateY();
  auto spin = RuntimeLayer(sample, "spin")->matrix();
  auto spinLegacy = RuntimeLayer(sample, "spinLegacy")->matrix();
  if (spin != spinLegacy) {
    return testing::AssertionFailure() << "rotation.z and rotation disagree";
  }
  pose->spin = RotationOf(spin);
  pose->stretchX = RuntimeLayer(sample, "stretchX")->matrix().getScaleX();
  pose->stretchY = RuntimeLayer(sample, "stretchY")->matrix().getScaleY();
  pose->pivotX = RuntimeLayer(sample, "pivotX")->matrix().getTranslateX();
  pose->pivotY = RuntimeLayer(sample, "pivotY")->matrix().getTranslateY();
  pose->fade = RuntimeLayer(sample, "fade")->alpha();
  pose->blink = RuntimeLayer(sample, "blink")->visible();
  pose->pose3D = RuntimeLayer(sample, "pose3D")->matrix3D().getRowColumn(0, 3);
  return testing::AssertionSuccess();
}

void CheckLayerChannels(const SampleScene& sample) {
  LayerPose pose = {};
  SeekTo(sample, 0);
  ASSERT_TRUE(ReadLayerPose(sample, &pose));
  EXPECT_FLOAT_EQ(pose.moveX, 0);
  EXPECT_FLOAT_EQ(pose.moveY, 0);
  EXPECT_NEAR(pose.spin, 0, 0.001f);
  EXPECT_FLOAT_EQ(pose.stretchX, 1);
  EXPECT_FLOAT_EQ(pose.stretchY, 1);
  EXPECT_FLOAT_EQ(pose.pivotX, 0);
  EXPECT_FLOAT_EQ(pose.pivotY, 0);
  EXPECT_FLOAT_EQ(pose.fade, 1);
  EXPECT_TRUE(pose.blink);
  EXPECT_FLOAT_EQ(pose.pose3D, 0);

  SeekTo(sample, MidPoint);
  ASSERT_TRUE(ReadLayerPose(sample, &pose));
  EXPECT_NEAR(pose.moveX, 50, 0.01f);
  EXPECT_NEAR(pose.moveY, 40, 0.01f);
  EXPECT_NEAR(pose.spin, 45, 0.01f);
  EXPECT_NEAR(pose.stretchX, 1.5f, 0.001f);
  EXPECT_NEAR(pose.stretchY, 0.75f, 0.001f);
  EXPECT_NEAR(pose.pivotX, -10, 0.01f);
  EXPECT_NEAR(pose.pivotY, -5, 0.01f);
  EXPECT_NEAR(pose.fade, 0.6f, 0.001f);

  // The visible and matrix3D channels hold their keys, so they are sampled inside a hold span.
  SeekTo(sample, OneSecond * 3 / 4);
  ASSERT_TRUE(ReadLayerPose(sample, &pose));
  EXPECT_FALSE(pose.blink);
  EXPECT_FLOAT_EQ(pose.pose3D, 10);

  SeekTo(sample, OneSecond);
  ASSERT_TRUE(ReadLayerPose(sample, &pose));
  EXPECT_FLOAT_EQ(pose.moveX, 100);
  EXPECT_FLOAT_EQ(pose.moveY, 80);
  EXPECT_NEAR(pose.spin, 90, 0.001f);
  EXPECT_FLOAT_EQ(pose.stretchX, 2);
  EXPECT_FLOAT_EQ(pose.stretchY, 0.5f);
  EXPECT_FLOAT_EQ(pose.pivotX, -20);
  EXPECT_FLOAT_EQ(pose.pivotY, -10);
  EXPECT_FLOAT_EQ(pose.fade, 0.2f);
  EXPECT_FALSE(pose.blink);
  EXPECT_FLOAT_EQ(pose.pose3D, 20);
}

const pagx::TypedChannel<float>* FindFloatChannel(const pagx::PAGXDocument* document,
                                                  const std::string& name) {
  for (auto animation : document->animations) {
    auto timeline = static_cast<pagx::Animation*>(animation);
    for (auto object : timeline->objects) {
      for (auto channel : object->channels) {
        if (channel->name == name && channel->valueType() == pagx::ChannelValueType::Float) {
          return static_cast<const pagx::TypedChannel<float>*>(channel);
        }
      }
    }
  }
  return nullptr;
}

float KeyValueAt(const pagx::TypedChannel<float>* channel, int64_t time) {
  auto frame = static_cast<double>(time) * 60.0 / static_cast<double>(OneSecond);
  const auto& keys = channel->keyframes;
  if (frame <= static_cast<double>(keys.front().time)) {
    return keys.front().value;
  }
  for (size_t i = 1; i < keys.size(); i++) {
    if (frame <= static_cast<double>(keys[i].time)) {
      auto span = static_cast<double>(keys[i].time - keys[i - 1].time);
      auto t = (frame - static_cast<double>(keys[i - 1].time)) / span;
      return static_cast<float>(keys[i - 1].value + (keys[i].value - keys[i - 1].value) * t);
    }
  }
  return keys.back().value;
}

// Drives the spring sample the way the mobile render targets do, one display frame per advance,
// and checks that every advance shows the key of its own frame and the last advance lands on the
// last key exactly.
void CheckDenseKeys(const SampleScene& sample) {
  auto xChannel = FindFloatChannel(sample.document.get(), "x");
  auto scaleChannel = FindFloatChannel(sample.document.get(), "scale.x");
  ASSERT_TRUE(xChannel != nullptr);
  ASSERT_TRUE(scaleChannel != nullptr);
  ASSERT_EQ(xChannel->keyframes.size(), 61u);
  ASSERT_EQ(scaleChannel->keyframes.size(), 61u);
  for (size_t i = 0; i < xChannel->keyframes.size(); i++) {
    EXPECT_EQ(xChannel->keyframes[i].time, static_cast<int64_t>(i));
    EXPECT_EQ(xChannel->keyframes[i].interpolation, pagx::KeyframeInterpolationType::Linear);
  }
  auto dot = RuntimeLayer(sample, "dot");
  ASSERT_TRUE(dot != nullptr);

  pagx::PlaybackController controller = {};
  controller.restart(sample.scene);
  EXPECT_FLOAT_EQ(dot->matrix().getTranslateX(), xChannel->keyframes.front().value);
  EXPECT_FLOAT_EQ(dot->matrix().getScaleX(), scaleChannel->keyframes.front().value);
  int64_t elapsed = 0;
  for (int frame = 1; frame <= 60; frame++) {
    auto ended = controller.advanceTimeline(sample.scene, 16667);
    elapsed += 16667;
    auto x = dot->matrix().getTranslateX();
    auto scale = dot->matrix().getScaleX();
    if (frame < 60) {
      EXPECT_FALSE(ended) << "frame " << frame;
      EXPECT_NEAR(x, KeyValueAt(xChannel, elapsed), 0.001f) << "frame " << frame;
      EXPECT_NEAR(scale, KeyValueAt(scaleChannel, elapsed), 0.0001f) << "frame " << frame;
      auto step =
          std::fabs(xChannel->keyframes[frame + 1].value - xChannel->keyframes[frame].value);
      EXPECT_NEAR(x, xChannel->keyframes[frame].value, step * 0.01f + 0.001f) << "frame " << frame;
    } else {
      EXPECT_TRUE(ended);
      EXPECT_EQ(x, xChannel->keyframes.back().value);
      EXPECT_EQ(scale, scaleChannel->keyframes.back().value);
    }
  }

  // Uneven display intervals still show the value of the elapsed time, never an earlier or a
  // later key.
  controller.restart(sample.scene);
  elapsed = 0;
  const int64_t intervals[] = {15000, 18334, 16000, 17333};
  int step = 0;
  while (true) {
    auto delta = intervals[step % 4];
    step++;
    auto ended = controller.advanceTimeline(sample.scene, delta);
    elapsed = std::min(elapsed + delta, OneSecond);
    auto x = dot->matrix().getTranslateX();
    if (ended) {
      EXPECT_EQ(elapsed, OneSecond);
      EXPECT_EQ(x, xChannel->keyframes.back().value);
      break;
    }
    EXPECT_NEAR(x, KeyValueAt(xChannel, elapsed), 0.001f) << "advance " << step;
    ASSERT_LT(step, 100);
  }
}

}  // namespace

/**
 * Test case: every Layer channel of the samples changes as the default timeline advances, on a
 * scene loaded from PAGX and on one decoded from the exported PAG binary. rotation.z drives the
 * same pose as rotation.
 */
PAGX_TEST(PAGXAnimationChannelTest, layer_channels) {
  auto sample = MakeScene(LoadSample("layer_channels.pagx"));
  ASSERT_TRUE(sample.animation != nullptr);
  CheckLayerChannels(sample);

  auto decoded = MakeScene(LoadSampleThroughPAG("layer_channels.pagx"));
  ASSERT_TRUE(decoded.animation != nullptr);
  CheckLayerChannels(decoded);
}

/**
 * Test case: the per-axis transform attributes rotationZ, scaleX and scaleY spell the same layer
 * pose as rotation and scale, both in the document and in the runtime layer.
 */
PAGX_TEST(PAGXAnimationChannelTest, layer_axis_attributes) {
  auto document = LoadSample("layer_channels.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto tiltZ = document->findNode<pagx::Layer>("tiltZ");
  auto flipXY = document->findNode<pagx::Layer>("flipXY");
  ASSERT_TRUE(tiltZ != nullptr);
  ASSERT_TRUE(flipXY != nullptr);
  EXPECT_FLOAT_EQ(tiltZ->rotation, 30);
  EXPECT_FLOAT_EQ(flipXY->scale.x, -1);
  EXPECT_FLOAT_EQ(flipXY->scale.y, 2);

  auto sample = MakeScene(document);
  ASSERT_TRUE(sample.scene != nullptr);
  auto tiltZLayer = RuntimeLayer(sample, "tiltZ");
  auto tiltLayer = RuntimeLayer(sample, "tilt");
  auto flipXYLayer = RuntimeLayer(sample, "flipXY");
  auto flipLayer = RuntimeLayer(sample, "flip");
  ASSERT_TRUE(tiltZLayer != nullptr && tiltLayer != nullptr);
  ASSERT_TRUE(flipXYLayer != nullptr && flipLayer != nullptr);
  EXPECT_NEAR(RotationOf(tiltZLayer->matrix()), 30, 0.001f);
  EXPECT_TRUE(tiltZLayer->matrix() == tiltLayer->matrix());
  EXPECT_FLOAT_EQ(flipXYLayer->matrix().getScaleX(), -1);
  EXPECT_FLOAT_EQ(flipXYLayer->matrix().getScaleY(), 2);
  EXPECT_TRUE(flipXYLayer->matrix() == flipLayer->matrix());
}

/**
 * Test case: every channel of the group, geometry, painter, trim path, range selector, filter and
 * layer style samples changes as the default timeline advances and ends exactly on its last key,
 * on a scene loaded from PAGX and on one decoded from the exported PAG binary.
 */
PAGX_TEST(PAGXAnimationChannelTest, element_channels) {
  auto sample = MakeScene(LoadSample("element_channels.pagx"));
  ASSERT_TRUE(sample.animation != nullptr);
  CheckElementChannels(sample);

  auto decoded = MakeScene(LoadSampleThroughPAG("element_channels.pagx"));
  ASSERT_TRUE(decoded.animation != nullptr);
  CheckElementChannels(decoded);
}

/**
 * Test case: a spring sampled once per frame into 61 linear keys plays without skipping or
 * repeating a frame when advanced one display frame at a time, and holds its last key exactly when
 * the playback ends, on a scene loaded from PAGX and on one decoded from the exported PAG binary.
 */
PAGX_TEST(PAGXAnimationChannelTest, dense_linear_keys) {
  auto sample = MakeScene(LoadSample("dense_linear.pagx"));
  ASSERT_TRUE(sample.animation != nullptr);
  CheckDenseKeys(sample);

  auto decoded = MakeScene(LoadSampleThroughPAG("dense_linear.pagx"));
  ASSERT_TRUE(decoded.animation != nullptr);
  CheckDenseKeys(decoded);
}

}  // namespace pag
