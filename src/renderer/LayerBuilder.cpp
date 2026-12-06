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

#include "LayerBuilder.h"
#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include "ToTGFX.h"
#include "base/utils/Log.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/BrightnessContrastFilter.h"
#include "pagx/nodes/BulgeFilter.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/CornerPinFilter.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DisplacementMapFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/GlowFilter.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/HueSaturationFilter.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LevelsIndividualFilter.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MaskPath.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/MosaicFilter.h"
#include "pagx/nodes/MotionTileFilter.h"
#include "pagx/nodes/Node.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialBlurFilter.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/StrokeLayerStyle.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/MixUtils.h"
#include "pagx/runtime/SequencePlayer.h"
#include "pagx/tgfx.h"
#include "pagx/types/ColorSpace.h"
#include "pagx/types/Data.h"
#include "pagx/types/FillRule.h"
#include "pagx/types/LayerPlacement.h"
#include "pagx/types/MergePathMode.h"
#include "pagx/types/RepeaterOrder.h"
#include "pagx/types/SelectorTypes.h"
#include "pagx/types/TileMode.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/BrightnessContrastLayerFilter.h"
#include "renderer/BulgeLayerFilter.h"
#include "renderer/CornerPinLayerFilter.h"
#include "renderer/DisplacementMapLayerFilter.h"
#include "renderer/DropShadowLayerFilter.h"
#include "renderer/GlowLayerFilter.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/GradientOverlayLayerFilter.h"
#include "renderer/HueSaturationLayerFilter.h"
#include "renderer/LevelsIndividualLayerFilter.h"
#include "renderer/MosaicLayerFilter.h"
#include "renderer/MotionBlurLayerFilter.h"
#include "renderer/MotionTileLayerFilter.h"
#include "renderer/OuterGlowLayerFilter.h"
#include "renderer/RadialBlurLayerFilter.h"
#include "renderer/StrokeLayerFilter.h"
#include "renderer/TextHolder.h"
#include "rendering/utils/PathUtil.h"
#include "tgfx/core/ColorSpace.h"
#include "tgfx/core/CustomTypeface.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/TextBlobBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/LayerMaskType.h"
#include "tgfx/layers/LayerPaint.h"
#include "tgfx/layers/LayerType.h"
#include "tgfx/layers/ShapeLayer.h"
#include "tgfx/layers/ShapeStyle.h"
#include "tgfx/layers/StrokeAlign.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/filters/BlendFilter.h"
#include "tgfx/layers/filters/BlurFilter.h"
#include "tgfx/layers/filters/ColorMatrixFilter.h"
#include "tgfx/layers/filters/DropShadowFilter.h"
#include "tgfx/layers/filters/InnerShadowFilter.h"
#include "tgfx/layers/filters/LayerFilter.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/layerstyles/BackgroundBlurStyle.h"
#include "tgfx/layers/layerstyles/DropShadowStyle.h"
#include "tgfx/layers/layerstyles/GlassStyle.h"
#include "tgfx/layers/layerstyles/InnerShadowStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"
#include "tgfx/layers/vectors/Ellipse.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Gradient.h"
#include "tgfx/layers/vectors/ImagePattern.h"
#include "tgfx/layers/vectors/MergePath.h"
#include "tgfx/layers/vectors/Polystar.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/Repeater.h"
#include "tgfx/layers/vectors/RoundCorner.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/StrokeStyle.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/TextModifier.h"
#include "tgfx/layers/vectors/TextPath.h"
#include "tgfx/layers/vectors/TextSelector.h"
#include "tgfx/layers/vectors/TrimPath.h"
#include "tgfx/layers/vectors/VectorGroup.h"

namespace pagx {

void RuntimeBinding::remove(const Node* node) {
  targets.erase(node);
  motionBlurTargets.erase(node);
  for (auto it = invertedMasks.begin(); it != invertedMasks.end();) {
    if (it->hostNode == node || it->maskNode == node) {
      it = invertedMasks.erase(it);
    } else {
      ++it;
    }
  }
  std::vector<std::shared_ptr<TextHolder>> stillAlive;
  for (auto& holder : textHolders) {
    if (holder != nullptr && !holder->removeNode(node)) {
      stillAlive.push_back(std::move(holder));
    }
  }
  textHolders = std::move(stillAlive);
}

// Per-category switches to skip PAGX layer effects during conversion to the tgfx layer tree.
// Each effect normally forces tgfx to allocate an offscreen surface at render time and run a
// sampling pass over the affected layer; large designs can carry hundreds of such effects
// whose combined offscreen cost dominates the frame budget. Flip individual switches to 1 in
// debug builds to measure how much of the rendering load is attributable to each effect type.
// The visual result with an effect disabled is wrong (missing shadows / blur), but everything
// downstream still parses, lays out, and renders without crashing.
//
// PAG_DISABLE_BACKGROUND_BLUR_STYLE: skips BackgroundBlurStyle (offscreen background snapshot
//   plus blur pass; usually the heaviest single category in dense designs).
// PAG_DISABLE_GLASS_STYLE:           skips GlassStyle (offscreen background snapshot with
//   refraction / dispersion / frost / edge-light passes; cost is comparable to or higher than
//   BackgroundBlurStyle since it runs the full glass shader on the sampled background).
// PAG_DISABLE_SHADOW_STYLES:         skips DropShadowStyle and InnerShadowStyle.
// PAG_DISABLE_LAYER_FILTERS:         skips all LayerFilters (BlurFilter, DropShadow/InnerShadow
//   filters, BlendFilter, ColorMatrixFilter). BlurFilter with very large sigma dominates here.
#define PAG_DISABLE_BACKGROUND_BLUR_STYLE 0
#define PAG_DISABLE_GLASS_STYLE 0
#define PAG_DISABLE_SHADOW_STYLES 0
#define PAG_DISABLE_LAYER_FILTERS 0

// Runtime target for a Layer's tgfx::Layer that keeps the layer transform decomposed into its
// animatable sources (x, y translation and the 2D matrix). The final tgfx matrix is recomposed as
// Translate(x, y) * matrix, mirroring applyLayerAttributes so x/y and matrix animations stack
// correctly instead of overwriting each other's setMatrix. Channels other than the transform fall
// through to the base RuntimeTarget writer table.
// Composed 2D transform of a layer: the authored baseline plus every transform channel applied so
// far. The layer target keeps the current state; its motion-blur shadow keeps the same state
// evaluated at the previous frame, so both compose with identical rules.
struct LayerTransformState {
  float x = 0;
  float y = 0;
  tgfx::Matrix matrix = tgfx::Matrix::I();
  tgfx::Matrix3D matrix3D = {};
  tgfx::Point anchor = {0, 0};
  tgfx::Point scale = {1, 1};
  float skew = 0;
  float skewAxis = 0;
  float rotation = 0;
  bool useDecomposed = false;
  bool useMatrix3D = false;

  void setMatrix3D(const tgfx::Matrix3D& value) {
    matrix3D = value;
    useMatrix3D = true;
  }

  bool apply(const std::string& channel, const KeyValue& value, float mix) {
    if (channel == "x") {
      const auto* v = std::get_if<float>(&value);
      if (v == nullptr) {
        return false;
      }
      x = MixFloat(x, *v, mix);
      return true;
    }
    if (channel == "y") {
      const auto* v = std::get_if<float>(&value);
      if (v == nullptr) {
        return false;
      }
      y = MixFloat(y, *v, mix);
      return true;
    }
    if (channel == "matrix") {
      const auto* v = std::get_if<Matrix>(&value);
      if (v == nullptr) {
        return false;
      }
      matrix = MixTGFXMatrix(matrix, ToTGFX(*v), mix);
      return true;
    }
    if (channel == "matrix3D") {
      const auto* v = std::get_if<Matrix3D>(&value);
      if (v == nullptr) {
        return false;
      }
      // 3D matrices mix element-wise (spec 6.2); the previous-frame shadow needs the same mixing
      // the live layer performs so the motion blur velocity matches the authored keyframes.
      auto target = ToTGFX3D(*v);
      for (int row = 0; row < 4; row++) {
        for (int column = 0; column < 4; column++) {
          auto from = matrix3D.getRowColumn(row, column);
          auto to = target.getRowColumn(row, column);
          target.setRowColumn(row, column, MixFloat(from, to, mix));
        }
      }
      setMatrix3D(target);
      return true;
    }
    // Decomposed channels (spec 6.2): each write updates the decomposed state; the effective
    // matrix is recomposed from it, so mixing anchor/scale/skew/rotation against the static
    // baseline works the same way x/y do.
    if (channel == "anchor.x" || channel == "anchor.y" || channel == "scale.x" ||
        channel == "scale.y") {
      const auto* v = std::get_if<float>(&value);
      if (v == nullptr) {
        return false;
      }
      useDecomposed = true;
      bool isX = channel == "anchor.x" || channel == "scale.x";
      if (channel[0] == 'a') {
        if (isX) {
          anchor.x = MixFloat(anchor.x, *v, mix);
        } else {
          anchor.y = MixFloat(anchor.y, *v, mix);
        }
      } else {
        if (isX) {
          scale.x = MixFloat(scale.x, *v, mix);
        } else {
          scale.y = MixFloat(scale.y, *v, mix);
        }
      }
      return true;
    }
    if (channel == "skew" || channel == "skewAxis" || channel == "rotation") {
      const auto* v = std::get_if<float>(&value);
      if (v == nullptr) {
        return false;
      }
      useDecomposed = true;
      if (channel == "skew") {
        skew = MixFloat(skew, *v, mix);
      } else if (channel == "skewAxis") {
        skewAxis = MixFloat(skewAxis, *v, mix);
      } else {
        rotation = MixFloat(rotation, *v, mix);
      }
      return true;
    }
    return false;
  }

  tgfx::Matrix compose() const {
    tgfx::Matrix result = {};
    if (useMatrix3D) {
      // The 2D projection tgfx uses for an affine matrix3D (Layer::matrix): the first two rows
      // with the translation column. The motion blur only needs this much of the transform.
      result.setAll(matrix3D.getRowColumn(0, 0), matrix3D.getRowColumn(0, 1),
                    matrix3D.getRowColumn(0, 3), matrix3D.getRowColumn(1, 0),
                    matrix3D.getRowColumn(1, 1), matrix3D.getRowColumn(1, 3));
    } else if (useDecomposed) {
      // Same composition order as BuildGroupMatrix minus the position translation.
      result = tgfx::Matrix::I();
      if (anchor.x != 0 || anchor.y != 0) {
        result = tgfx::Matrix::MakeTrans(-anchor.x, -anchor.y);
      }
      if (scale.x != 1 || scale.y != 1) {
        result = tgfx::Matrix::MakeScale(scale.x, scale.y) * result;
      }
      if (skew != 0) {
        result = tgfx::Matrix::MakeRotate(skewAxis) * result;
        tgfx::Matrix shear = tgfx::Matrix::I();
        shear.setSkewX(std::tan(-skew * 3.14159265f / 180.0f));
        result = shear * result;
        result = tgfx::Matrix::MakeRotate(-skewAxis) * result;
      }
      if (rotation != 0) {
        result = tgfx::Matrix::MakeRotate(rotation) * result;
      }
    } else {
      result = matrix;
    }
    if (x != 0 || y != 0) {
      result = tgfx::Matrix::MakeTrans(x, y) * result;
    }
    return result;
  }
};

struct LayerRuntimeTarget : RuntimeTarget {
  LayerTransformState current;
  // Motion-blur shadow: the same transform evaluated at frame N-1, plus the authored seed it is
  // restored to whenever the previous-frame index changes.
  LayerTransformState previous;
  LayerTransformState baseline;
  // Motion-blur filter plus the layer's filter list with and without it. The filter is inserted
  // only on frames where the sampled transforms differ, keeping no-op frames on the direct draw
  // path: any layer filter forces an offscreen pass, which changes edge coverage and color
  // rounding even when the shader would sample a zero velocity.
  std::shared_ptr<MotionBlurLayerFilter> motionBlurFilter = nullptr;
  std::vector<std::shared_ptr<tgfx::LayerFilter>> motionBlurActiveFilters = {};
  std::vector<std::shared_ptr<tgfx::LayerFilter>> motionBlurInactiveFilters = {};
  bool motionBlurActive = false;
  int64_t lastPreviousFrame = -1;
  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (channel == "matrix3D") {
      const auto* v = std::get_if<Matrix3D>(&value);
      if (v == nullptr) {
        return false;
      }
      // 3D matrices mix element-wise (the sampled-per-frame migration keeps gaps dense, spec
      // 6.2); matrix3D bypasses the recomposed 2D pipeline and writes the tgfx layer directly.
      auto* layer = static_cast<tgfx::Layer*>(const_cast<void*>(rawObject()));
      if (layer == nullptr) {
        return false;
      }
      auto current3D = layer->matrix3D();
      auto target = ToTGFX3D(*v);
      for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
          auto a = current3D.getRowColumn(r, c);
          auto b = target.getRowColumn(r, c);
          target.setRowColumn(r, c, MixFloat(a, b, mix));
        }
      }
      layer->setMatrix3D(target);
      // Keep the shadow state in step: the motion blur composes both its current and previous
      // transforms from these states.
      current.setMatrix3D(target);
      return true;
    }
    if (current.apply(channel, value, mix)) {
      recompose();
      return true;
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  // Feeds a transform channel evaluated at frame N-1 into the motion-blur shadow. The shadow is
  // restored to the authored baseline whenever the previous-frame index changes, so all animations
  // targeting the layer accumulate in the same order as the current-state writes.
  bool applyPreviousTransform(const std::string& channel, const KeyValue& value,
                              float mix) override {
    if (motionBlurFilter == nullptr || !previous.apply(channel, value, mix)) {
      return false;
    }
    motionBlurFilter->setMatrices(previous.compose(), current.compose());
    setMotionBlurActive(!motionBlurFilter->shouldSkip());
    return true;
  }

  void beginPreviousTransform(int64_t previousFrame) override {
    if (motionBlurFilter == nullptr) {
      return;
    }
    if (previousFrame < 0) {
      // Frame 0 (or a seek back to it) has no predecessor, so the effect is a no-op this frame.
      lastPreviousFrame = previousFrame;
      previous = baseline;
      setMotionBlurActive(false);
      return;
    }
    if (previousFrame == lastPreviousFrame) {
      // A second animation writing the same frame accumulates into the existing shadow.
      return;
    }
    lastPreviousFrame = previousFrame;
    previous = baseline;
  }

  void setMotionBlurFilter(std::shared_ptr<MotionBlurLayerFilter> filter,
                           std::vector<std::shared_ptr<tgfx::LayerFilter>> activeFilters,
                           std::vector<std::shared_ptr<tgfx::LayerFilter>> inactiveFilters) {
    motionBlurFilter = std::move(filter);
    motionBlurActiveFilters = std::move(activeFilters);
    motionBlurInactiveFilters = std::move(inactiveFilters);
    motionBlurActive = false;
  }

  void clearMotionBlurFilter() {
    motionBlurFilter = nullptr;
    motionBlurActiveFilters.clear();
    motionBlurInactiveFilters.clear();
    motionBlurActive = false;
  }

  bool hasWriter(const std::string& channel) const override {
    if (channel == "x" || channel == "y" || channel == "matrix" || channel == "matrix3D" ||
        channel == "anchor.x" || channel == "anchor.y" || channel == "scale.x" ||
        channel == "scale.y" || channel == "skew" || channel == "skewAxis" ||
        channel == "rotation") {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }

  // Reads x / y back from the animated translation (current.x / current.y), not the final
  // composed layer matrix. The forward transform composes Translate(x, y) * matrix, so the
  // composed matrix translate also folds in the matrix's own translation; returning x / y gives
  // the true channel value the two-way binding should observe. Other channels fall through to the
  // base reader table.
  bool read(const std::string& channel, KeyValue* out) const override {
    if (channel == "x" || channel == "y") {
      if (out == nullptr) {
        return false;
      }
      *out = KeyValue{channel == "x" ? current.x : current.y};
      return true;
    }
    return RuntimeTarget::read(channel, out);
  }

  // Seeds the transform state from the node's authored values so the first animated frame mixes
  // against the static baseline rather than an identity, and stores it as the previous-frame seed.
  void initTransform(float x, float y, const tgfx::Matrix& matrix) {
    current.x = x;
    current.y = y;
    current.matrix = matrix;
    current.useDecomposed = false;
    current.matrix3D = tgfx::Matrix3D(matrix);
    current.useMatrix3D = false;
    previous = current;
    baseline = current;
  }

  // Seeds the decomposed state from the node's authored decomposed fields (spec 6.2); the first
  // decomposed-channel write switches the target over to recomposing from this state.
  void initDecomposed(const Layer* node) {
    if (node == nullptr) {
      return;
    }
    current.anchor = {node->anchor.x, node->anchor.y};
    current.scale = {node->scale.x, node->scale.y};
    current.skew = node->skew;
    current.skewAxis = node->skewAxis;
    current.rotation = node->rotation;
    previous = current;
    baseline = current;
  }

 private:
  // Adds or removes the motion blur filter from the live tgfx layer. The layer identity and its
  // other filters are preserved, and the toggle only happens when the sampled transforms switch
  // between equal and different.
  void setMotionBlurActive(bool active) {
    if (motionBlurActive == active) {
      return;
    }
    auto* layer = static_cast<tgfx::Layer*>(const_cast<void*>(rawObject()));
    if (layer == nullptr) {
      return;
    }
    layer->setFilters(active ? motionBlurActiveFilters : motionBlurInactiveFilters);
    motionBlurActive = active;
  }

  void recompose() {
    auto* layer = static_cast<tgfx::Layer*>(const_cast<void*>(rawObject()));
    if (layer == nullptr) {
      return;
    }
    layer->setMatrix(current.compose());
  }
};

// Drives a tgfx::ShapePath's geometry from per-point float channels named "point{i}.x" /
// "point{i}.y". Used for an animated CSS `clip-path` contour mask: the HTML importer emits one
// x / y channel per path point and this target mixes each coordinate then rebuilds the whole
// tgfx::Path from the mutable point array. CSS only interpolates clip-paths that share structure
// (same shape function, same vertex count), so the verb list and point count stay fixed across the
// animation and channel index {i} maps one-to-one onto PathData point {i}. Points are held in the
// node's PathData (unscaled) space; `scale` (the Path's renderScale) is applied on rebuild so the
// keyframe values stay in the same coordinate space the importer authored them in.
struct PathRuntimeTarget : RuntimeTarget {
  std::shared_ptr<tgfx::ShapePath> shapePath = nullptr;
  std::vector<PathVerb> verbs = {};
  std::vector<tgfx::Point> points = {};
  float scale = 1.0f;

  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (channel == "data") {
      // Whole-path channel (spec 6.1): the evaluated PathData replaces the geometry. The value
      // may be the evaluator's thread-local interpolation scratch, so copy the verbs and points
      // out synchronously. Hold keyframes can switch structures, so the verb list is replaced
      // as well; mixing is not defined for whole paths and applies the value directly.
      (void)mix;
      const auto* v = std::get_if<PathData*>(&value);
      if (v == nullptr || *v == nullptr) {
        return true;
      }
      verbs = (*v)->verbs();
      points.clear();
      points.reserve((*v)->countPoints());
      for (const auto& p : (*v)->points()) {
        points.push_back(tgfx::Point::Make(p.x, p.y));
      }
      rebuild();
      return true;
    }
    size_t index = 0;
    bool isX = false;
    if (ParsePointChannel(channel, index, isX)) {
      const auto* v = std::get_if<float>(&value);
      if (v == nullptr || index >= points.size()) {
        return true;
      }
      if (isX) {
        points[index].x = MixFloat(points[index].x, *v, mix);
      } else {
        points[index].y = MixFloat(points[index].y, *v, mix);
      }
      rebuild();
      return true;
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  bool hasWriter(const std::string& channel) const override {
    if (channel == "data") {
      return true;
    }
    size_t index = 0;
    bool isX = false;
    if (ParsePointChannel(channel, index, isX)) {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }

 private:
  // Parses a "point{N}.x" / "point{N}.y" channel name into a point index and axis. Returns false
  // for any other channel so the base writer table handles it.
  static bool ParsePointChannel(const std::string& channel, size_t& index, bool& isX) {
    if (channel.rfind("point", 0) != 0) {
      return false;
    }
    auto dot = channel.rfind('.');
    if (dot == std::string::npos || dot + 2 != channel.size()) {
      return false;
    }
    char axis = channel[dot + 1];
    if (axis != 'x' && axis != 'y') {
      return false;
    }
    if (dot <= 5) {
      return false;
    }
    size_t value = 0;
    for (size_t i = 5; i < dot; i++) {
      char c = channel[i];
      if (c < '0' || c > '9') {
        return false;
      }
      value = value * 10 + static_cast<size_t>(c - '0');
    }
    index = value;
    isX = (axis == 'x');
    return true;
  }

  void rebuild() {
    tgfx::Path path = {};
    size_t idx = 0;
    for (auto verb : verbs) {
      switch (verb) {
        case PathVerb::Move:
          if (idx < points.size()) path.moveTo(points[idx].x * scale, points[idx].y * scale);
          idx += 1;
          break;
        case PathVerb::Line:
          if (idx < points.size()) path.lineTo(points[idx].x * scale, points[idx].y * scale);
          idx += 1;
          break;
        case PathVerb::Quad:
          if (idx + 1 < points.size()) {
            path.quadTo(points[idx].x * scale, points[idx].y * scale, points[idx + 1].x * scale,
                        points[idx + 1].y * scale);
          }
          idx += 2;
          break;
        case PathVerb::Cubic:
          if (idx + 2 < points.size()) {
            path.cubicTo(points[idx].x * scale, points[idx].y * scale, points[idx + 1].x * scale,
                         points[idx + 1].y * scale, points[idx + 2].x * scale,
                         points[idx + 2].y * scale);
          }
          idx += 3;
          break;
        case PathVerb::Close:
          path.close();
          break;
      }
    }
    if (shapePath != nullptr) {
      shapePath->setPath(std::move(path));
    }
  }
};

// Whole-path layer masks (spec 7.6): a layer's MaskPath list combines into ONE path with the
// legacy RenderMasks semantics - the first usable mask seeds the combined path (a leading
// Subtract mode flips its inversion), every subsequent mask merges through its mode's path op,
// and expansion grows or shrinks the shape - and the result clips the layer through a tgfx
// ShapeLayer mask. The mask layer draws a single opaque-filled combined path, so tgfx's
// MaskContext extracts it as a direct clipPath (no offscreen pass), matching the legacy
// recorder's saveClip. Each MaskPath node gets one runtime target updating its slot in the
// shared state; any "path" channel application rebuilds the combined geometry.
struct PathMaskRuntimeTarget : RuntimeTarget {
  struct SharedState {
    struct Entry {
      MaskPath* node = nullptr;
      // Owned copy of the entry's current geometry. The evaluated PathData value may be the
      // evaluator's thread-local interpolation scratch, which the NEXT channel application
      // overwrites - storing the pointer would alias every entry onto the last evaluation, so
      // the tgfx conversion happens eagerly here.
      tgfx::Path currentPath = {};
    };
    std::vector<Entry> entries = {};
    // Kept alive so late channel applications (the layer may outlive the build context) still
    // have a mask layer to update. Clip mode drives one combined-path layer; feather mode drives
    // one layer per entry (see rebuildFeather).
    std::shared_ptr<tgfx::ShapeLayer> maskLayer = nullptr;
    bool featherMode = false;
    std::vector<std::shared_ptr<tgfx::ShapeLayer>> featherLayers = {};

    // The legacy renderer switches the whole layer to its feather mask (pag::FeatherMask) as
    // soon as any mask carries a feather or a non-opaque opacity.
    static bool NeedsFeatherMode(const std::vector<MaskPath*>& maskPaths) {
      for (auto* maskPath : maskPaths) {
        if (maskPath != nullptr && (maskPath->feather.x != 0.0f || maskPath->feather.y != 0.0f ||
                                    maskPath->opacity != 1.0f)) {
          return true;
        }
      }
      return false;
    }

    void rebuild() {
      if (featherMode) {
        rebuildFeather();
      } else {
        rebuildClip();
      }
    }

    // Mirrors pag::FeatherMask::draw: every usable mask paints its own coverage at its opacity,
    // blurred by feather / 2, and the results composite with SrcOver - the mask modes do not
    // combine paths in this mode. An inverted mask covers only its own bounding box minus the
    // shape, because the legacy rasterizes each mask into a surface sized to the path bounds.
    void rebuildFeather() {
      bool isFirst = true;
      for (size_t i = 0; i < entries.size() && i < featherLayers.size(); i++) {
        auto* maskPath = entries[i].node;
        tgfx::Path path = entries[i].currentPath;
        if (maskPath == nullptr || maskPath->maskMode == MaskMode::None || path.isEmpty()) {
          featherLayers[i]->setPath({});
          continue;
        }
        pag::ExpandPath(&path, maskPath->expansion);
        auto inverted = maskPath->inverted;
        if (isFirst) {
          isFirst = false;
          if (maskPath->maskMode == MaskMode::Subtract) {
            inverted = !inverted;
          }
        }
        auto bounds = path.getBounds();
        if (ceilf(bounds.width()) == 0.0f || ceilf(bounds.height()) == 0.0f) {
          featherLayers[i]->setPath({});
          continue;
        }
        if (inverted) {
          tgfx::Path boxPath = {};
          boxPath.addRect(tgfx::Rect::MakeXYWH(bounds.x(), bounds.y(), ceilf(bounds.width()),
                                               ceilf(bounds.height())));
          boxPath.addPath(path, tgfx::PathOp::Difference);
          path = boxPath;
        }
        featherLayers[i]->setPath(std::move(path));
      }
    }

    // Mirrors pag::RenderMasks: returns false when no usable mask remains (every entry skipped),
    // which maps to an inverse-empty clip (everything visible), matching the legacy behavior
    // where an empty combined mask means "no masking at all".
    void rebuildClip() {
      tgfx::Path combined = {};
      bool isFirst = true;
      for (auto& entry : entries) {
        auto* maskPath = entry.node;
        if (maskPath == nullptr || maskPath->maskMode == MaskMode::None) {
          continue;
        }
        auto path = entry.currentPath;
        if (path.isEmpty()) {
          continue;
        }
        pag::ExpandPath(&path, maskPath->expansion);
        auto inverted = maskPath->inverted;
        if (isFirst && maskPath->maskMode == MaskMode::Subtract) {
          inverted = !inverted;
        }
        if (inverted) {
          path.toggleInverseFillType();
        }
        if (isFirst) {
          isFirst = false;
          combined = path;
        } else {
          combined.addPath(
              path,
              pag::ToPathOp(static_cast<pag::MaskMode>(static_cast<int>(maskPath->maskMode))));
        }
      }
      if (isFirst) {
        tgfx::Path everything = {};
        everything.toggleInverseFillType();
        combined = everything;
      }
      if (combined.isInverseFillType()) {
        // Materialize the unbounded complement into a concrete region: the mask renders through
        // a picture whose extent comes from the path's control points, so an inverse fill would
        // be rasterized only within the shape's own bounds and the complement outside them
        // (usually most of the canvas) would drop out, hiding the target. Intersecting with a
        // generous rect gives the complement real extent; the exact legacy behavior (an
        // unbounded clip) is indistinguishable inside any sane content bounds.
        tgfx::Path boundsPath = {};
        boundsPath.addRect(tgfx::Rect::MakeLTRB(-100000.0f, -100000.0f, 100000.0f, 100000.0f));
        boundsPath.addPath(combined, tgfx::PathOp::Intersect);
        combined = boundsPath;
      }
      if (maskLayer != nullptr) {
        maskLayer->setPath(std::move(combined));
      }
    }

    // Mirrors pag::RenderMasks' usability gate: open or empty shapes contribute nothing. The
    // closedness check reads the PAGX PathData (tgfx::Path exposes no verb inspection), so it
    // runs at conversion time and unusable entries store an empty path.
    static tgfx::Path ConvertUsablePath(const PathData* pathData) {
      if (pathData == nullptr || pathData->isEmpty()) {
        return {};
      }
      const auto& verbs = pathData->verbs();
      if (verbs.empty() || verbs.back() != PathVerb::Close) {
        return {};
      }
      return ToTGFX(*pathData);
    }
  };

  std::shared_ptr<SharedState> state = nullptr;
  size_t slot = 0;

  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (state == nullptr || slot >= state->entries.size()) {
      return RuntimeTarget::apply(channel, value, mix);
    }
    if (channel == "path") {
      // Whole-path values may be the evaluator's thread-local interpolation scratch; converting
      // to tgfx here copies the data out before the next evaluation reuses the scratch.
      (void)mix;
      const auto* v = std::get_if<PathData*>(&value);
      if (v == nullptr) {
        return true;
      }
      state->entries[slot].currentPath = SharedState::ConvertUsablePath(*v);
      state->rebuild();
      return true;
    }
    if (channel == "expansion") {
      const auto* v = std::get_if<float>(&value);
      auto* maskPath = state->entries[slot].node;
      if (v == nullptr || maskPath == nullptr) {
        return false;
      }
      // Expansion only scales the cached geometry, so the combined mask must be rebuilt exactly
      // like a path write.
      maskPath->expansion = MixFloat(maskPath->expansion, *v, mix);
      state->rebuild();
      return true;
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  bool hasWriter(const std::string& channel) const override {
    if (channel == "path" || channel == "expansion") {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }
};

// Runtime target for a Text's tgfx::Text. Text-shaping channels (text / fontFamily / fontStyle /
// fontSize / letterSpacing / fauxBold / fauxItalic) are intercepted and forwarded to the shared
// TextHolder, which records the change and reshapes once per draw. The x / y position channels
// fall through to the base writer table (WriteTextX / WriteTextY) and mutate the tgfx::Text
// directly, so position animation stays lightweight and independent of reshaping.
struct TextRuntimeTarget : RuntimeTarget {
  std::shared_ptr<TextHolder> holder = nullptr;
  Text* node = nullptr;

  static bool IsShapingChannel(const std::string& channel) {
    return channel == "text" || channel == "fontFamily" || channel == "fontStyle" ||
           channel == "fontSize" || channel == "letterSpacing" || channel == "tracking" ||
           channel == "baselineShift" || channel == "firstBaseLine" || channel == "fauxBold" ||
           channel == "fauxItalic";
  }

  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (holder != nullptr && IsShapingChannel(channel)) {
      holder->apply(node, channel, value, mix);
      return true;
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  bool hasWriter(const std::string& channel) const override {
    if (holder != nullptr && IsShapingChannel(channel)) {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }

  bool read(const std::string& channel, KeyValue* out) const override {
    if (holder != nullptr && IsShapingChannel(channel)) {
      return holder->read(node, channel, out);
    }
    return RuntimeTarget::read(channel, out);
  }
};

// Runtime target for a TextBox node: forwards the container-level layout channels to the shared
// TextHolder, which mutates its TextLayoutParams and re-lays-out on the next flush.
struct TextBoxRuntimeTarget : RuntimeTarget {
  std::shared_ptr<TextHolder> holder = nullptr;

  explicit TextBoxRuntimeTarget(std::shared_ptr<TextHolder> textHolder)
      : holder(std::move(textHolder)) {
  }

  static bool IsContainerChannel(const std::string& channel) {
    return channel == "textAlign" || channel == "writingMode" || channel == "lineHeight" ||
           channel == "width" || channel == "boxWidth" || channel == "height" ||
           channel == "boxHeight" || channel == "wordWrap" || channel == "overflow";
  }

  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (holder != nullptr && IsContainerChannel(channel)) {
      holder->applyContainer(channel, value, mix);
      return true;
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  bool hasWriter(const std::string& channel) const override {
    if (holder != nullptr && IsContainerChannel(channel)) {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }
};

// Context threaded through convertGroup/convertVectorElement/convertText while converting a
// TextBox's children. Carries the shared TextHolder all child Texts attach to (they share one
// line-breaking layout), plus each child's inverse matrix and the box padding so a reshape
// reproduces the layout coordinate transform. Null / empty for standalone Texts and plain Groups.
struct TextBoxConvertContext {
  std::shared_ptr<TextHolder> holder = nullptr;
  std::unordered_map<Text*, tgfx::Matrix> inverseMatrices = {};
  float paddingLeft = 0.0f;
  float paddingTop = 0.0f;
};

// Decode a data URI (e.g., "data:image/png;base64,...") to an Image.
// The legacy runtime sizes a filtered layer's offscreen buffer from the largest magnification any
// effect applies to the layer content: a corner pin that stretches a small source over a large
// quad has to rasterize the input at that magnification or the warped result turns blurry. The
// migrated layer carries the same multiplier so both runtimes filter the same pixels.
static float LegacyFilterScaleFactor(const Layer* node) {
  auto bounds = node->layoutBounds();
  if (bounds.width <= 0.0f || bounds.height <= 0.0f) {
    return 1.0f;
  }
  auto factor = 1.0f;
  for (auto* filter : node->filters) {
    if (filter == nullptr || filter->nodeType() != NodeType::CornerPinFilter) {
      continue;
    }
    auto* cornerPin = static_cast<const CornerPinFilter*>(filter);
    auto minX = std::min(std::min(cornerPin->upperLeft.x, cornerPin->upperRight.x),
                         std::min(cornerPin->lowerLeft.x, cornerPin->lowerRight.x));
    auto maxX = std::max(std::max(cornerPin->upperLeft.x, cornerPin->upperRight.x),
                         std::max(cornerPin->lowerLeft.x, cornerPin->lowerRight.x));
    auto minY = std::min(std::min(cornerPin->upperLeft.y, cornerPin->upperRight.y),
                         std::min(cornerPin->lowerLeft.y, cornerPin->lowerRight.y));
    auto maxY = std::max(std::max(cornerPin->upperLeft.y, cornerPin->upperRight.y),
                         std::max(cornerPin->lowerLeft.y, cornerPin->lowerRight.y));
    auto scaleX = (maxX - minX) / bounds.width;
    auto scaleY = (maxY - minY) / bounds.height;
    factor *= std::max(1.0f, std::max(scaleX, scaleY));
  }
  return factor;
}

// A layer whose whole content is one rectangle painted with a raster image. No sampling above the
// layer's own pixel grid can add detail there, so the filter input scale is capped at 1: the
// legacy runtime does the same for its image layers.
static bool IsRasterImageLayer(const Layer* node) {
  if (node->contents.size() != 2 || node->contents[0] == nullptr || node->contents[1] == nullptr) {
    return false;
  }
  if (node->contents[0]->nodeType() != NodeType::Rectangle ||
      node->contents[1]->nodeType() != NodeType::Fill) {
    return false;
  }
  auto* fill = static_cast<const Fill*>(node->contents[1]);
  return fill->color != nullptr && fill->color->nodeType() == NodeType::ImagePattern;
}

static std::shared_ptr<tgfx::Image> ImageFromDataURI(const std::string& dataURI) {
  auto data = DecodeBase64DataURI(dataURI);
  if (!data) {
    return nullptr;
  }
  return tgfx::Image::MakeFromEncoded(ToTGFXData(data));
}

// Build context that maintains state during layer tree construction. Designed so the same
// instance can be reused: the session-based flow keeps the context alive after build() so that
// later rebuildForFilePath() calls can find the already-created tgfx layers and regenerate
// their contents in place.
class LayerBuilderContext {
 public:
  LayerBuilderContext() = default;
  virtual ~LayerBuilderContext() = default;

  void setDocument(const PAGXDocument* document) {
    _document = document;
  }

  // Builds a single Composition's subtree, exposed for PAGComposition runtime slots that need
  // their own independent layerMap. The returned LayerBuildResult.root is a fresh container layer
  // populated with the composition's child layers. Per-slot mask resolution still runs on the
  // returned tree so layer styles, filters, etc. behave the same as the document-wide build.
  LayerBuildResult buildSubtree(const Composition* comp) {
    auto root = tgfx::Layer::Make();
    if (comp != nullptr) {
      for (const auto& child : comp->layers) {
        recordContainingSize(child, comp->width, comp->height);
        auto childLayer = convertLayer(child);
        if (childLayer) {
          root->addChild(childLayer);
        }
      }
      resolvePendingMasks();
      resolvePendingDisplacementMaps();
    }
    LayerBuildResult result = std::move(_result);
    _result = {};
    result.root = root;
    return result;
  }

  LayerBuildResult buildWithMap(const PAGXDocument& document) {
    auto root = build(document);
    LayerBuildResult result = {};
    result.root = root;
    // Transfer the RuntimeBinding populated during build()/convertLayer so callers (PAGScene,
    // BuildForRuntime) can drive animation channel writers. The layerMap below is rebuilt
    // separately and must not be clobbered, so we move only the binding rather than the whole
    // _result.
    result.binding = std::move(_result.binding);
    _result = {};
    // LayerBuildResult exposes a 1:1 pagx Layer -> tgfx Layer map for historical reasons. When
    // a Composition is referenced by multiple Layers a single pagx Layer node actually produces
    // several tgfx Layers; we only surface the first one here to keep the public contract
    // stable. Session users that need every copy go through getTgfxLayers() instead.
    result.layerMap.reserve(_tgfxLayersByPagxLayer.size());
    for (const auto& [pagxLayer, tgfxLayers] : _tgfxLayersByPagxLayer) {
      if (!tgfxLayers.empty()) {
        result.layerMap.emplace(pagxLayer, tgfxLayers.front());
      }
    }
    return result;
  }

  // Rewrites the current state of a single Layer node onto its existing tgfx::Layer, preserving the
  // tgfx::Layer object identity so handles holding it stay valid. Reuses the supplied binding both
  // to look up the existing layer and to refresh masks. Vector contents, layer attributes, styles
  // and filters are regenerated from the node's current fields. Returns false if the node has no
  // tgfx::Layer in the binding (e.g. it was never built or belongs to another composition slot).
  bool refreshLayerInPlace(const Layer* node, RuntimeBinding* binding) {
    if (node == nullptr || binding == nullptr) {
      return false;
    }
    auto layer = binding->get<tgfx::Layer>(node);
    if (layer == nullptr) {
      return false;
    }
    _result.binding = std::move(*binding);
    // applyLayerAttributes only assigns the mutable attributes when they differ from the default,
    // and the mask is only re-applied when node->mask is set, so reset them first; otherwise an
    // edit that cleared a matrix / blendMode / scrollRect / style / filter / mask would keep the
    // previously built value instead of reverting to the default.
    layer->setMatrix(tgfx::Matrix::I());
    layer->setMatrix3D(tgfx::Matrix3D::I());
    layer->setPreserve3D(false);
    layer->setBlendMode(ToTGFX(BlendMode::Normal));
    layer->setAllowsEdgeAntialiasing(true);
    layer->setPassThroughBackground(true);
    layer->setScrollRect(tgfx::Rect::MakeEmpty());
    // Collect style/filter nodes currently bound to this layer's styles and filters before
    // resetting them, so we can clean up entries for any that were removed from node->styles or
    // node->filters after the rebuild.
    std::vector<const Node*> oldStyles;
    for (const auto& tgfxStyle : layer->layerStyles()) {
      const auto* styleNode = _result.binding.findNode(tgfxStyle.get());
      if (styleNode != nullptr) {
        oldStyles.push_back(styleNode);
      }
    }
    std::vector<const Node*> oldFilters;
    for (const auto& tgfxFilter : layer->filters()) {
      const auto* filterNode = _result.binding.findNode(tgfxFilter.get());
      if (filterNode != nullptr) {
        oldFilters.push_back(filterNode);
      }
    }
    layer->setLayerStyles({});
    layer->setFilters({});
    layer->setMask(nullptr);
    // Regenerate vector contents in place; composition slot layers carry no contents and keep their
    // runtime-populated children untouched. Only a tgfx::VectorLayer can hold contents. A node that
    // gained contents was promoted above, and one whose contents were cleared (now empty, but still
    // a VectorLayer) drops its stale elements via setContents({}). The type guard keeps the cast
    // safe for plain layers that never had contents.
    // Collect old content elements that are currently bound so we can unbind those no longer present
    // in node->contents after the rebuild. Without this, stale binding entries for removed elements
    // (Fill/Stroke/Elements) remain in the RuntimeBinding, and shared ColorSource/Image unbind logic
    // never triggers for them.
    std::vector<Element*> oldElements;
    if (layer->type() == tgfx::LayerType::Vector) {
      auto* vecLayer = static_cast<tgfx::VectorLayer*>(layer.get());
      for (const auto& content : vecLayer->contents()) {
        collectElementTree(content.get(), &oldElements);
      }
    }
    // Untrack all old elements from the reverse index before rebuilding, so that convertXxx (which
    // calls trackColorSource/trackImage) starts from a clean slate. Surviving elements will be
    // re-tracked during convertVectorElement; removed elements stay un-tracked and are cleaned up
    // below. Without this, every refreshLayerInPlace call would append duplicate entries to the
    // colorSourceUsers / imageUsers maps.
    for (auto* element : oldElements) {
      untrackElementColorSource(element);
    }
    // Clear old TextHolder entries for surviving Text elements before convertText rebuilds them.
    // convertText's setTarget destroys the old TextRuntimeTarget for the node, but the old
    // TextHolder still references it via entry.target; wireTextRuntime then appends a fresh holder
    // without removing the stale one. Removing the binding now erases the old target and prunes the
    // holder entry, so no dangling entry.target survives into flushTextHolders (use-after-free).
    for (auto* element : oldElements) {
      if (element->nodeType() == NodeType::Text) {
        _result.binding.remove(element);
      }
    }
    if (node->composition == nullptr && layer->type() == tgfx::LayerType::Vector) {
      auto* vectorLayer = static_cast<tgfx::VectorLayer*>(layer.get());
      std::vector<std::shared_ptr<tgfx::VectorElement>> contents = {};
      contents.reserve(node->contents.size());
      for (const auto& element : node->contents) {
        auto tgfxElement = convertVectorElement(element);
        if (tgfxElement) {
          contents.push_back(tgfxElement);
        }
      }
      vectorLayer->setContents(contents);
    }
    // Unbind content elements that were removed from node->contents. A Group/TextBox subtree
    // element is considered removed only when it cannot be reached from any top-level content.
    if (!oldElements.empty()) {
      std::vector<Element*> removed;
      for (auto* element : oldElements) {
        if (!isElementInContents(element, node->contents)) {
          removed.push_back(element);
        }
      }
      if (!removed.empty()) {
        unbindContentElements(removed);
      }
    }
    applyLayerAttributes(node, layer.get());
    // Unbind style/filter nodes that were removed from node->styles or node->filters.
    for (const auto* styleNode : oldStyles) {
      if (std::find(node->styles.begin(), node->styles.end(), styleNode) == node->styles.end()) {
        _result.binding.remove(styleNode);
      }
    }
    for (const auto* filterNode : oldFilters) {
      if (std::find(node->filters.begin(), node->filters.end(), filterNode) ==
          node->filters.end()) {
        _result.binding.remove(filterNode);
      }
    }
    // Re-seed the decomposed transform baseline from the node's current authored values, mirroring
    // the initial build (see convertLayer). The Layer's x / y / matrix channels are AnimLayout, so a
    // document edit to them must update the LayerRuntimeTarget baseline; otherwise a concurrent
    // transform animation would mix against the stale baseline. The target installed for a Layer
    // node is always a LayerRuntimeTarget (convertLayer), so the static_cast is safe.
    auto* layerTarget = static_cast<LayerRuntimeTarget*>(_result.binding.getTarget(node));
    if (layerTarget != nullptr) {
      auto layerPos = node->renderPosition();
      layerTarget->initTransform(layerPos.x, layerPos.y, ToTGFX(BuildLayerEffectiveMatrix(node)));
    }
    if (node->mask != nullptr) {
      _pendingMasks.emplace_back(layer, node, node->mask, ToTGFXMaskType(node->maskType));
      resolvePendingMasks();
      resolvePendingDisplacementMaps();
    }
    // Reconcile nested child layers (Layer.children) so additions and removals are reflected.
    // Composition slot layers are skipped: their children come from the runtime composition slot,
    // not from convertLayer's child recursion.
    if (node->composition == nullptr) {
      reconcileChildLayers(node, layer.get());
    }
    *binding = std::move(_result.binding);
    return true;
  }

  // Reconciles the direct child tgfx layers of a plain (non-composition) Layer node against its
  // current node->children list. Child nodes that still map to a tgfx layer are reused (handles stay
  // valid); newly added child nodes are built into the binding; removed children are detached and
  // unbound (recursively, including their descendants). Surviving children are reordered to match
  // the document order.
  void reconcileChildLayers(const Layer* node, tgfx::Layer* parentLayer) {
    std::unordered_set<const tgfx::Layer*> kept = {};
    for (const auto& child : node->children) {
      if (child == nullptr) {
        continue;
      }
      auto childLayer = _result.binding.get<tgfx::Layer>(child);
      if (childLayer == nullptr) {
        // Newly added: build its full subtree (and bindings) via the normal convertLayer path.
        childLayer = convertLayer(child);
      }
      if (childLayer != nullptr) {
        // addChild moves an existing child to the top, so appending in document order yields the
        // correct final z-order.
        parentLayer->addChild(childLayer);
        kept.insert(childLayer.get());
      }
    }
    // Detach and unbind children whose source node was removed from node->children. Iterate a copy
    // since removeFromParent mutates the parent's child list. The whole-path mask layer attached
    // via setMask is runtime-owned (not a document child) and stays.
    auto ownedMask = parentLayer->mask();
    auto tgfxChildren = parentLayer->children();
    for (const auto& tgfxChild : tgfxChildren) {
      if (ownedMask != nullptr && tgfxChild == ownedMask) {
        continue;
      }
      if (kept.find(tgfxChild.get()) == kept.end()) {
        unbindSubtree(tgfxChild.get());
        tgfxChild->removeFromParent();
      }
    }
  }

  // Recursively drops binding entries for a detached tgfx layer subtree so removed nodes leave no
  // stale node->object mapping behind. A Layer's vector content elements are bound as their own
  // entries keyed by the Element node (not as tgfx layer children), so they are unbound explicitly
  // when the owning Layer node is found; otherwise removing a layer subtree would leak those
  // element bindings and leave dangling Node* keys.
  void unbindSubtree(const tgfx::Layer* layer) {
    if (layer == nullptr) {
      return;
    }
    const Node* owner = _result.binding.findNode(layer);
    if (owner != nullptr) {
      if (owner->nodeType() == NodeType::Layer) {
        unbindContentElements(static_cast<const Layer*>(owner)->contents);
      }
      _result.binding.remove(owner);
    }
    for (const auto& child : layer->children()) {
      unbindSubtree(child.get());
    }
  }

  // Drops binding entries for a list of vector content-element nodes, recursing into nested element
  // containers (Group / TextBox) so the whole element subtree of a removed layer is unbound. A
  // Fill/Stroke's color source (and a gradient's ColorStops) is bound separately and may be shared
  // via an "@id" reference, so it is unbound only when no surviving Fill/Stroke still references it.
  void unbindContentElements(const std::vector<Element*>& elements) {
    for (auto* element : elements) {
      if (element == nullptr) {
        continue;
      }
      auto type = element->nodeType();
      if (type == NodeType::Group || type == NodeType::TextBox) {
        unbindContentElements(static_cast<const Group*>(element)->elements);
      } else if (type == NodeType::Fill) {
        auto* fill = static_cast<const Fill*>(element);
        _result.binding.untrackColorSource(fill->color, element);
        unbindColorSourceIfUnreferenced(fill->color, element);
      } else if (type == NodeType::Stroke) {
        auto* stroke = static_cast<const Stroke*>(element);
        _result.binding.untrackColorSource(stroke->color, element);
        unbindColorSourceIfUnreferenced(stroke->color, element);
      }
      _result.binding.remove(element);
    }
  }

  // Recursively collects all descendant elements from a Group/TextBox tree by walking the tgfx
  // VectorElement hierarchy rather than the node tree. The node tree may have already been
  // modified (elements erased from Group->elements), but the tgfx tree still holds the full
  // pre-rebuild structure at the time oldElements are collected in refreshLayerInPlace. This
  // ensures removed nested elements (e.g., Fill inside a Group) are captured and later unbound.
  void collectElementTree(const tgfx::VectorElement* tgfxElement, std::vector<Element*>* out) {
    if (tgfxElement == nullptr) {
      return;
    }
    const auto* nodeFromTgfx = _result.binding.findNode(tgfxElement);
    if (nodeFromTgfx == nullptr || nodeFromTgfx->nodeType() == NodeType::Layer) {
      return;
    }
    auto* element = const_cast<Element*>(static_cast<const Element*>(nodeFromTgfx));
    out->push_back(element);
    auto nodeType = element->nodeType();
    if (nodeType == NodeType::Group || nodeType == NodeType::TextBox) {
      auto* tgfxGroup = static_cast<const tgfx::VectorGroup*>(tgfxElement);
      for (const auto& child : tgfxGroup->elements()) {
        collectElementTree(child.get(), out);
      }
    }
  }

  // Untracks the color source reverse-index entry for Fill/Stroke elements. If the color source
  // is an ImagePattern, also untracks its imageUsers entry. Called before rebuilding content during
  // refreshLayerInPlace so that surviving elements are re-tracked by convertXxx without accumulating
  // duplicate entries.
  void untrackElementColorSource(Element* element) {
    if (element == nullptr) {
      return;
    }
    auto type = element->nodeType();
    if (type == NodeType::Fill) {
      auto* fill = static_cast<const Fill*>(element);
      untrackColorSourceAndImage(fill->color, element);
    } else if (type == NodeType::Stroke) {
      auto* stroke = static_cast<const Stroke*>(element);
      untrackColorSourceAndImage(stroke->color, element);
    }
  }

  void untrackColorSourceAndImage(const ColorSource* colorSource, const Node* owner) {
    if (colorSource == nullptr) {
      return;
    }
    _result.binding.untrackColorSource(colorSource, owner);
    if (colorSource->nodeType() == NodeType::ImagePattern) {
      auto* pattern = static_cast<const ImagePattern*>(colorSource);
      if (pattern->image) {
        _result.binding.untrackImage(pattern->image, pattern);
      }
    }
  }

  // Returns true if the element is reachable from any of the top-level contents, recursing into
  // Group/TextBox containers.
  static bool isElementInContents(Element* target, const std::vector<Element*>& contents) {
    for (auto* element : contents) {
      if (element == target) {
        return true;
      }
      auto type = element->nodeType();
      if (type == NodeType::Group || type == NodeType::TextBox) {
        if (isElementInContents(target, static_cast<const Group*>(element)->elements)) {
          return true;
        }
      }
    }
    return false;
  }

  // Unbinds a Fill/Stroke color source, but only if no Fill/Stroke other than excludedOwner still
  // points at it. Shared color sources (referenced by several painters via "@id") stay bound as long
  // as any referencing painter survives. A gradient's ColorStop bindings are owned children of the
  // gradient and are dropped together with it; an ImagePattern's Image is an independently shareable
  // resource and is dropped only when no surviving ImagePattern still references it. excludedOwner is
  // the painter currently being removed; its own binding is dropped by the caller, so it must not
  // count as a surviving reference.
  void unbindColorSourceIfUnreferenced(const ColorSource* color, const Element* excludedOwner) {
    if (color == nullptr || !_result.binding.contains(color)) {
      return;
    }
    if (_result.binding.isColorSourceShared(color, excludedOwner)) {
      return;
    }
    if (color->nodeType() == NodeType::ImagePattern) {
      auto* pattern = static_cast<const ImagePattern*>(color);
      if (pattern->image) {
        _result.binding.untrackImage(pattern->image, pattern);
      }
      unbindImageIfUnreferenced(pattern);
    } else if (color->nodeType() != NodeType::SolidColor) {
      for (const auto* stop : static_cast<const Gradient*>(color)->colorStops) {
        _result.binding.remove(stop);
      }
    }
    _result.binding.remove(color);
  }

  // Unbinds the Image bound for an ImagePattern that is about to be removed, but only if no surviving
  // ImagePattern other than pattern still references the same Image node. An Image is a shareable
  // "@id" resource, so dropping it unconditionally would break other patterns still using it.
  void unbindImageIfUnreferenced(const ImagePattern* pattern) {
    const Image* image = pattern->image;
    if (image == nullptr || !_result.binding.contains(image)) {
      return;
    }
    if (_result.binding.isImageShared(image, pattern)) {
      return;
    }
    _result.binding.remove(image);
  }

  // Builds a single Layer node into the supplied binding and returns its new tgfx::Layer. Mirrors
  // the runtime convertLayer path (composition slots stay empty containers) so the produced layer
  // matches one created during the initial build, then hands the populated binding back.
  std::shared_ptr<tgfx::Layer> buildLayerInto(const Layer* node, RuntimeBinding* binding) {
    _result.binding = std::move(*binding);
    auto layer = convertLayer(node);
    resolvePendingMasks();
    resolvePendingDisplacementMaps();
    *binding = std::move(_result.binding);
    return layer;
  }

  std::shared_ptr<tgfx::Layer> build(const PAGXDocument& document) {
    _document = &document;
    // Build layer tree.
    auto rootLayer = tgfx::Layer::Make();
    // Apply canvas clipping: the root layer clips to the canvas dimensions.
    rootLayer->setScrollRect(tgfx::Rect::MakeWH(document.width, document.height));
    for (const auto& layer : document.layers) {
      recordContainingSize(layer, document.width, document.height);
      auto childLayer = convertLayer(layer);
      if (childLayer) {
        rootLayer->addChild(childLayer);
      }
    }
    resolvePendingMasks();
    resolvePendingDisplacementMaps();
    return rootLayer;
  }

  void resolvePendingMasks() {
    for (const auto& [layer, hostPagx, maskPagx, maskType] : _pendingMasks) {
      auto it = _tgfxLayersByPagxLayer.find(maskPagx);
      if (it != _tgfxLayersByPagxLayer.end() && !it->second.empty()) {
        auto maskLayer = it->second.front();
        // tgfx requires mask layer to be visible for hasValidMask() check.
        // The mask layer won't be drawn because maskOwner is set.
        maskLayer->setVisible(true);
        // A tgfx layer holds a single mask. When the target also carries mask paths, the matte
        // masks the path-mask layer instead: the target is then masked by P x matte (or
        // P x (1 - matte) when inverted), the same product the legacy renderer composes.
        auto host = layer;
        auto pathMask = _pathMaskLayers.find(layer.get());
        if (pathMask != _pathMaskLayers.end() && layer->mask() == pathMask->second) {
          host = pathMask->second;
        }
        host->setMask(maskLayer);
        host->setMaskType(maskType);
        if (maskType == tgfx::LayerMaskType::AlphaInverted ||
            maskType == tgfx::LayerMaskType::LuminanceInverted ||
            maskType == tgfx::LayerMaskType::ContourInverted) {
          // An empty inverse matte must leave the host fully visible; tgfx's empty-inverse clip
          // can hide it instead, so the scene drops the mask while the source renders empty.
          _result.binding.setInvertedMask(hostPagx, maskPagx, host, maskLayer);
        }
      }
    }
    _pendingMasks.clear();
  }

  void resolvePendingDisplacementMaps() {
    for (const auto& [filter, targetPagx, mapPagx] : _pendingDisplacementMaps) {
      auto mapIt = _tgfxLayersByPagxLayer.find(mapPagx);
      auto targetIt = _tgfxLayersByPagxLayer.find(targetPagx);
      if (mapIt != _tgfxLayersByPagxLayer.end() && !mapIt->second.empty() &&
          targetIt != _tgfxLayersByPagxLayer.end() && !targetIt->second.empty()) {
        filter->setTargetLayer(targetIt->second.front());
        filter->setMapLayer(mapIt->second.front());
        auto targetSize = legacyBoundsSize(targetPagx);
        filter->setTargetSize(targetSize.first, targetSize.second);
        auto mapSize = legacyBoundsSize(mapPagx);
        filter->setDisplacementSize(mapSize.first, mapSize.second);
      }
    }
    _pendingDisplacementMaps.clear();
  }

  // Records the size of the composition a layer node directly lives in. Shape and text layers
  // resolve their legacy getBounds through the containing composition, so every build entry
  // point that converts a composition's children records it here; the context outlives the
  // builds, letting runtime single-layer refreshes keep resolving sizes recorded earlier.
  void recordContainingSize(const Layer* node, float width, float height) {
    if (node != nullptr) {
      _containingSizeByPagxLayer[node] = {width, height};
    }
  }

  // Mirrors pag::Layer::getBounds() for the displacement map shader inputs: the referenced
  // composition's size for precompose layers, the seeded layer size for image layers, and the
  // containing composition's size for shape/text layers. Returns {0, 0} when unknown - the
  // filter then falls back to the tgfx layer bounds (children union), which is only an
  // approximation. Solid layers have no seeded size, so they land on the containing fallback
  // until a sample needs the exact legacy width/height semantics.
  std::pair<float, float> legacyBoundsSize(const Layer* node) {
    if (node->composition != nullptr) {
      return {node->composition->width, node->composition->height};
    }
    if (!std::isnan(node->width) && node->width > 0 && !std::isnan(node->height) &&
        node->height > 0) {
      return {node->width, node->height};
    }
    auto it = _containingSizeByPagxLayer.find(node);
    if (it != _containingSizeByPagxLayer.end()) {
      return it->second;
    }
    return {0.0f, 0.0f};
  }

  // Returns every tgfx layer produced for the given pagx Layer. Order matches convertLayer()
  // invocation order; an empty vector means the pagx Layer was never visited.
  std::vector<std::shared_ptr<tgfx::Layer>> getTgfxLayers(const Layer* pagxLayer) const {
    auto it = _tgfxLayersByPagxLayer.find(pagxLayer);
    if (it == _tgfxLayersByPagxLayer.end()) {
      return {};
    }
    return it->second;
  }

  // Evicts any cached tgfx::Image whose backing Image node has the given filePath so the next
  // conversion goes through getOrCreateImage() again and re-reads the node's runtimeImage.
  void invalidateImagesByFilePath(const PAGXDocument& document, const std::string& filePath) {
    if (filePath.empty()) {
      return;
    }
    for (auto& node : document.nodes) {
      if (!node || node->nodeType() != NodeType::Image) {
        continue;
      }
      auto* imageNode = static_cast<const Image*>(node.get());
      if (imageNode->filePath != filePath) {
        continue;
      }
      _imageCache.erase(imageNode);
    }
  }

  // Drops the entire image cache. Must be called when the document's node tree undergoes
  // structural changes (e.g. notifyChange with node additions/removals) because the raw Image*
  // keys may become dangling after such edits.
  void invalidateAllImages() {
    _imageCache.clear();
  }

  // Builds the tgfx VectorElement list for a pagx Layer's contents, skipping elements that
  // convert to null. Shared by convertVectorLayer() (initial build) and rebuildVectorContents()
  // (progressive image refresh) so the two paths cannot drift.
  std::vector<std::shared_ptr<tgfx::VectorElement>> buildVectorContents(const Layer* node) {
    std::vector<std::shared_ptr<tgfx::VectorElement>> contents;
    contents.reserve(node->contents.size());
    for (const auto& element : node->contents) {
      auto tgfxElement = convertVectorElement(element);
      if (tgfxElement) {
        contents.push_back(tgfxElement);
      }
    }
    return contents;
  }

  // Regenerates the contents of a VectorLayer by walking the original pagx Layer's contents
  // list through convertVectorElement(). Non-VectorLayer targets are skipped because they do
  // not own a setContents()-style slot (Composition container layers etc).
  bool rebuildVectorContents(const Layer* pagxLayer, tgfx::Layer* tgfxLayer) {
    if (!pagxLayer || !tgfxLayer || tgfxLayer->type() != tgfx::LayerType::Vector) {
      return false;
    }
    auto* vectorLayer = static_cast<tgfx::VectorLayer*>(tgfxLayer);
    vectorLayer->setContents(buildVectorContents(pagxLayer));
    return true;
  }

 protected:
  std::shared_ptr<tgfx::Layer> convertLayer(const Layer* node) {
    if (!node) {
      return nullptr;
    }

    std::shared_ptr<tgfx::Layer> layer = nullptr;

    if (node->composition != nullptr) {
      // Layer references a composition - render composition content
      layer = convertComposition(node->composition);
    } else if (!node->contents.empty()) {
      layer = convertVectorLayer(node);
    } else {
      layer = tgfx::VectorLayer::Make();
    }

    if (layer) {
      // Install a transform-aware target so the Layer's x / y / matrix channels share one
      // recomposed tgfx matrix. set() preserves any existing object, so install before set().
      auto target = std::unique_ptr<RuntimeTarget>(new LayerRuntimeTarget());
      auto* layerTarget =
          static_cast<LayerRuntimeTarget*>(_result.binding.setTarget(node, std::move(target)));
      // Register layer for mask lookups and later rebuildForFilePath(). A single pagx Layer
      // may appear here multiple times when its owning Composition is instanced more than
      // once, so we append rather than overwrite.
      _tgfxLayersByPagxLayer[node].push_back(layer);
      _result.binding.set(node, layer);
      bindLayerChannels(node);

      applyLayerAttributes(node, layer.get());
      // Seed the decomposed transform from the authored values so the first animated frame mixes
      // against the static baseline. applyLayerAttributes has already composed them into the layer.
      if (layerTarget != nullptr) {
        auto layerPos = node->renderPosition();
        layerTarget->initTransform(layerPos.x, layerPos.y, ToTGFX(BuildLayerEffectiveMatrix(node)));
        layerTarget->initDecomposed(node);
      }

      // Queue mask to be applied in second pass.
      if (node->mask != nullptr) {
        _pendingMasks.emplace_back(layer, node, node->mask, ToTGFXMaskType(node->maskType));
      }
      // Whole-path layer masks (spec 7.6) attach directly: the combined clip path is
      // self-contained (no cross-layer references), so unlike track mattes it needs no second
      // pass. A layer with both mask paths and a track matte chains them in resolvePendingMasks.
      if (!node->maskPaths.empty()) {
        attachPathMask(layer.get(), node);
      }

      for (const auto& child : node->children) {
        auto childLayer = convertLayer(child);
        if (childLayer) {
          layer->addChild(childLayer);
        }
      }
    }

    return layer;
  }

  static void WriteLayerAlpha(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* layer = static_cast<tgfx::Layer*>(object);
    layer->setAlpha(MixFloat(layer->alpha(), *v, mix));
  }

  static void WriteLayerVisible(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<tgfx::Layer*>(object)->setVisible(*v);
  }

  static void WriteLayerBlendMode(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<int>(&value);
    if (v == nullptr) {
      return;
    }
    auto mode = static_cast<BlendMode>(*v);
    static_cast<tgfx::Layer*>(object)->setBlendMode(ToTGFX(mode));
  }

  static void WriteLayerName(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<std::string>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<tgfx::Layer*>(object)->setName(*v);
  }

  static bool ReadLayerBlendMode(const void* object, KeyValue* out) {
    auto mode = FromTGFX(static_cast<const tgfx::Layer*>(object)->blendMode());
    *out = KeyValue{static_cast<int>(mode)};
    return true;
  }

  static bool ReadLayerName(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::Layer*>(object)->name()};
    return true;
  }

  // x / y / matrix are handled by LayerRuntimeTarget::apply (they share one recomposed matrix), so
  // they are not registered as plain writers here.
  void bindLayerChannels(const Layer* node) {
    _result.binding.setAccessor(node, "alpha", WriteLayerAlpha,
                                ReadScalar<tgfx::Layer, &tgfx::Layer::alpha>);
    _result.binding.setAccessor(node, "visible", WriteLayerVisible,
                                ReadBoolean<tgfx::Layer, &tgfx::Layer::visible>);
    _result.binding.setAccessor(node, "blendMode", WriteLayerBlendMode, ReadLayerBlendMode);
    _result.binding.setAccessor(node, "name", WriteLayerName, ReadLayerName);
  }

  // Builds the whole-path mask for a layer's MaskPath list (spec 7.6): one opaque-filled
  // ShapeLayer whose path is the legacy-style combination of every entry, attached as the
  // target layer's Alpha mask. The opaque single-path mask lets tgfx's MaskContext collapse it
  // into a direct clipPath, replicating the legacy recorder's saveClip without an offscreen
  // pass. Per-MaskPath runtime targets keep the combined path live when "path" channels animate
  // (mask coordinates live in the layer's local content space, the space tgfx evaluates a mask
  // with no relative transform in, matching the legacy clip-then-transform order).
  void attachPathMask(tgfx::Layer* target, const Layer* node) {
    if (target == nullptr) {
      return;
    }
    auto state = std::make_shared<PathMaskRuntimeTarget::SharedState>();
    state->featherMode = PathMaskRuntimeTarget::SharedState::NeedsFeatherMode(node->maskPaths);
    std::shared_ptr<tgfx::Layer> maskLayer = nullptr;
    if (state->featherMode) {
      maskLayer = tgfx::Layer::Make();
    } else {
      auto clipLayer = tgfx::ShapeLayer::Make();
      // Opaque white: the mask only reads coverage, and MaskContext's clip extraction requires
      // an opaque brush.
      clipLayer->setFillStyle(tgfx::ShapeStyle::Make(tgfx::Color::White()));
      state->maskLayer = clipLayer;
      maskLayer = clipLayer;
    }
    for (auto* maskPath : node->maskPaths) {
      if (maskPath == nullptr) {
        continue;
      }
      PathMaskRuntimeTarget::SharedState::Entry entry = {};
      entry.node = maskPath;
      entry.currentPath = PathMaskRuntimeTarget::SharedState::ConvertUsablePath(maskPath->path);
      state->entries.push_back(entry);
      if (state->featherMode) {
        auto entryLayer = tgfx::ShapeLayer::Make();
        entryLayer->setFillStyle(tgfx::ShapeStyle::Make(tgfx::Color::White()));
        entryLayer->setAlpha(maskPath->opacity);
        if (maskPath->feather.x != 0.0f || maskPath->feather.y != 0.0f) {
          // pag::FeatherMask blurs with ImageFilter::Blur(feather / 2); BlurFilter forwards the
          // same blurriness (scaled by the content scale).
          entryLayer->setFilters(
              {tgfx::BlurFilter::Make(maskPath->feather.x / 2.0f, maskPath->feather.y / 2.0f)});
        }
        maskLayer->addChild(entryLayer);
        state->featherLayers.push_back(entryLayer);
      }
      auto pathTarget = std::unique_ptr<PathMaskRuntimeTarget>(new PathMaskRuntimeTarget());
      pathTarget->state = state;
      pathTarget->slot = state->entries.size() - 1;
      _result.binding.setTarget(maskPath, std::move(pathTarget));
    }
    state->rebuild();
    // The mask layer joins the target's subtree so both share a root (tgfx hasValidMask rejects
    // detached masks); setMask marks it maskOwner, which hides it from drawing and bounds.
    target->addChild(maskLayer);
    target->setMask(maskLayer);
    target->setMaskType(tgfx::LayerMaskType::Alpha);
    _pathMaskLayers[target] = maskLayer;
  }

  // Converts a Composition slot. The base (static) build expands the composition's layers in place
  // so a standalone build (optimizer / CLI rendering / exporters) renders a complete tree.
  // RuntimeLayerBuilderContext overrides this to return an empty container that the runtime
  // PAGComposition populates per-slot, keeping multiple references to one Composition independent.
  virtual std::shared_ptr<tgfx::Layer> convertComposition(const Composition* comp) {
    if (!comp) {
      return nullptr;
    }
    auto containerLayer = tgfx::Layer::Make();
    for (const auto& compLayer : comp->layers) {
      recordContainingSize(compLayer, comp->width, comp->height);
      auto childLayer = convertLayer(compLayer);
      if (childLayer) {
        containerLayer->addChild(childLayer);
      }
    }
    return containerLayer;
  }

  std::shared_ptr<tgfx::Layer> convertVectorLayer(const Layer* node) {
    auto layer = tgfx::VectorLayer::Make();
    layer->setContents(buildVectorContents(node));
    return layer;
  }

  // Generate TextBlob for a Text node using GlyphRunRenderer with the given inverse matrix.
  // For standalone Text (not inside TextBox), inverseMatrix is Identity.
  // For TextBox children, inverseMatrix cancels the cumulative Group transforms.
  static void PrepareTextBlob(Text* text, const tgfx::Matrix& inverseMatrix) {
    if (!text->glyphData->layoutRuns.empty()) {
      text->glyphData->textBlob =
          GlyphRunRenderer::BuildTextBlobFromLayoutRuns(text->glyphData->layoutRuns, inverseMatrix);
    } else if (!text->glyphRuns.empty()) {
      GlyphRunRenderer::BuildTextBlob(text, inverseMatrix);
    }
  }

  // FNV-1a 64-bit mixing step over a raw byte range. Kept as an explicit helper (no lambda)
  // so ComputeTextBlobFingerprint stays readable while honoring the no-lambda project rule.
  static void FnvMix(uint64_t* h, const void* data, size_t bytes) {
    constexpr uint64_t FNV_PRIME = 0x100000001b3ULL;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i) {
      *h ^= p[i];
      *h *= FNV_PRIME;
    }
  }

  // Mixes a contiguous container (size prefix + element bytes) into the running FNV hash.
  template <typename Vec>
  static void FnvMixVector(uint64_t* h, const Vec& vec) {
    size_t n = vec.size();
    FnvMix(h, &n, sizeof(n));
    if (n > 0) {
      FnvMix(h, vec.data(), n * sizeof(vec[0]));
    }
  }

  // Fingerprint over every input GlyphRunRenderer::BuildTextBlob consumes. When BuildTextBlob is
  // changed to read a new field, that field MUST be mixed in here — otherwise the cache may serve
  // stale glyphs.
  static uint64_t ComputeTextBlobFingerprint(const Text* text, const tgfx::Matrix& inverseMatrix) {
    // FNV-1a 64-bit. Collision probability for ~5K entries is ~10^-12, and the glyphSum secondary
    // check guards the rare miss.
    constexpr uint64_t FNV_OFFSET = 0xcbf29ce484222325ULL;
    uint64_t h = FNV_OFFSET;
    // 1. Inverse matrix (6 floats).
    float matrixValues[6] = {0};
    inverseMatrix.get6(matrixValues);
    FnvMix(&h, matrixValues, sizeof(matrixValues));
    // 2. Faux bold / italic flags
    bool fauxFlags[2] = {text->fauxBold, text->fauxItalic};
    FnvMix(&h, fauxFlags, sizeof(fauxFlags));
    // 3. GlyphRun count
    size_t runCount = text->glyphRuns.size();
    FnvMix(&h, &runCount, sizeof(runCount));
    // 4. Per-run geometry.
    for (const auto* run : text->glyphRuns) {
      if (!run) {
        uint8_t nullMarker = 0;
        FnvMix(&h, &nullMarker, sizeof(nullMarker));
        continue;
      }
      const Font* fontPtr = run->font;
      FnvMix(&h, &fontPtr, sizeof(fontPtr));
      FnvMix(&h, &run->fontSize, sizeof(run->fontSize));
      FnvMix(&h, &run->x, sizeof(run->x));
      FnvMix(&h, &run->y, sizeof(run->y));
      FnvMixVector(&h, run->glyphs);
      FnvMixVector(&h, run->positions);
      FnvMixVector(&h, run->xOffsets);
      FnvMixVector(&h, run->scales);
      FnvMixVector(&h, run->rotations);
      FnvMixVector(&h, run->skews);
      FnvMixVector(&h, run->anchors);
    }
    return h;
  }

  // Total glyph count across all GlyphRuns. Used as a cheap secondary key check so a 64-bit
  // hash collision (already < 1 in 10^12) cannot promote to a wrong-render bug — a mismatched
  // glyphSum forces a rebuild rather than reuse.
  static size_t SumGlyphCount(const Text* text) {
    size_t sum = 0;
    for (const auto* run : text->glyphRuns) {
      if (run) sum += run->glyphs.size();
    }
    return sum;
  }

  // Cached wrapper around PrepareTextBlob. Looks up the fingerprint first; on hit reuses the
  // TextBlob and per-glyph anchors from the cache. On miss builds via PrepareTextBlob and
  // stashes the result.
  void prepareTextBlobCached(Text* text, const tgfx::Matrix& inverseMatrix) {
    if (!text || !text->glyphData) return;
    // Already prepared in this build session (or a previous instance hit the same cache slot).
    if (text->glyphData->textBlob) return;
    // The runtime-shaping path uses layoutRuns rather than glyphRuns; the fingerprint scheme
    // here covers only the embedded glyphRuns path, which is what cocraft exports. Fall back
    // to the uncached path for layoutRuns to stay correct.
    if (!text->glyphData->layoutRuns.empty() || text->glyphRuns.empty()) {
      PrepareTextBlob(text, inverseMatrix);
      return;
    }
    auto fingerprint = ComputeTextBlobFingerprint(text, inverseMatrix);
    size_t glyphSum = SumGlyphCount(text);
    auto it = _textBlobCache.find(fingerprint);
    if (it != _textBlobCache.end() && it->second.glyphSum == glyphSum) {
      text->glyphData->textBlob = it->second.textBlob;
      text->glyphData->anchors = it->second.anchors;
      return;
    }
    PrepareTextBlob(text, inverseMatrix);
    if (text->glyphData->textBlob) {
      _textBlobCache[fingerprint] =
          TextBlobCacheEntry{glyphSum, text->glyphData->textBlob, text->glyphData->anchors};
    }
  }

  // Prepare TextBlobs for all Text children of a TextBox by applying inverse matrices.
  // This must happen at render time (not layout time) so that tgfx's StrokePainter can
  // detect the Group transform via geometry->matrix changes between apply() and draw().
  void prepareTextBoxTextBlobs(const TextBox* textBox) {
    std::vector<Text*> childText;
    std::vector<tgfx::Matrix> matrices;
    TextLayout::CollectTextElements(textBox->elements, childText, matrices);

    for (size_t i = 0; i < childText.size(); i++) {
      tgfx::Matrix inverse = {};
      if (!matrices[i].invert(&inverse)) {
        continue;
      }
      prepareTextBlobCached(childText[i], inverse);
    }
  }

  std::shared_ptr<tgfx::VectorElement> convertVectorElement(Element* node) {
    if (!node) {
      return nullptr;
    }

    std::shared_ptr<tgfx::VectorElement> result = nullptr;
    switch (node->nodeType()) {
      case NodeType::Rectangle:
        result = convertRectangle(static_cast<const Rectangle*>(node));
        break;
      case NodeType::Ellipse:
        result = convertEllipse(static_cast<const Ellipse*>(node));
        break;
      case NodeType::Polystar:
        result = convertPolystar(static_cast<const Polystar*>(node));
        break;
      case NodeType::Path:
        result = convertPath(static_cast<const Path*>(node));
        break;
      case NodeType::Text:
        result = convertText(static_cast<Text*>(node));
        break;
      case NodeType::Fill:
        result = convertFill(static_cast<const Fill*>(node));
        break;
      case NodeType::Stroke:
        result = convertStroke(static_cast<const Stroke*>(node));
        break;
      case NodeType::TrimPath:
        result = convertTrimPath(static_cast<const TrimPath*>(node));
        break;
      case NodeType::TextPath:
        result = convertTextPath(static_cast<const TextPath*>(node));
        break;
      case NodeType::RoundCorner:
        result = convertRoundCorner(static_cast<const RoundCorner*>(node));
        break;
      case NodeType::MergePath:
        result = convertMergePath(static_cast<const MergePath*>(node));
        break;
      case NodeType::Repeater:
        result = convertRepeater(static_cast<const Repeater*>(node));
        break;
      case NodeType::TextModifier:
        result = convertTextModifier(static_cast<const TextModifier*>(node));
        break;
      case NodeType::Group:
        result = convertGroup(static_cast<const Group*>(node));
        break;
      case NodeType::TextBox: {
        auto* textBox = static_cast<const TextBox*>(node);
        if (textBox->elements.empty()) {
          return nullptr;
        }
        prepareTextBoxTextBlobs(textBox);
        result = convertTextBox(textBox);
        break;
      }
      default:
        break;
    }
    return result;
  }

  // Templated writer for the common "scalar float channel = setter(Mix(getter, value, mix))"
  // pattern, eliminating one near-identical writer per animatable float property.
  template <typename T, auto Getter, auto Setter>
  static void WriteMixedFloat(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(MixFloat((obj->*Getter)(), *v, mix));
  }

  // Templated writer for tgfx Color channels (setter takes const Color&).
  template <typename T, auto Getter, auto Setter>
  static void WriteMixedColor(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(MixTGFXColor((obj->*Getter)(), ToTGFX(*v), mix));
  }

  // Templated writer for a width/height component of a tgfx Size-valued property. WidthAxis selects
  // which component the channel drives; the other component is preserved.
  template <typename T, auto Getter, auto Setter, bool WidthAxis>
  static void WriteSizeAxis(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    auto size = (obj->*Getter)();
    if (WidthAxis) {
      size.width = MixFloat(size.width, *v, mix);
    } else {
      size.height = MixFloat(size.height, *v, mix);
    }
    (obj->*Setter)(size);
  }

  // Templated writer for an x/y component of a tgfx Point-valued property.
  template <typename T, auto Getter, auto Setter, bool XAxis>
  static void WritePointAxis(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    auto point = (obj->*Getter)();
    if (XAxis) {
      point.x = MixFloat(point.x, *v, mix);
    } else {
      point.y = MixFloat(point.y, *v, mix);
    }
    (obj->*Setter)(point);
  }

  // Templated readers symmetric to the writers above. syncBack uses these to flow the current
  // target value back into a ViewModel property; each reads the same getter its writer mixes
  // against, so a channel that can be driven can also be read back. They always have a value, so
  // they return true.
  template <typename T, auto Getter>
  static bool ReadScalar(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<float>((static_cast<const T*>(object)->*Getter)())};
    return true;
  }

  template <typename T, auto Getter>
  static bool ReadBoolean(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<bool>((static_cast<const T*>(object)->*Getter)())};
    return true;
  }

  template <typename T, auto Getter>
  static bool ReadInteger(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<int>((static_cast<const T*>(object)->*Getter)())};
    return true;
  }

  template <typename T, auto Getter>
  static bool ReadColorChannel(const void* object, KeyValue* out) {
    auto c = (static_cast<const T*>(object)->*Getter)();
    *out = KeyValue{Color{c.red, c.green, c.blue, c.alpha}};
    return true;
  }

  template <typename T, auto Getter, bool WidthAxis>
  static bool ReadSizeAxis(const void* object, KeyValue* out) {
    auto size = (static_cast<const T*>(object)->*Getter)();
    *out = KeyValue{WidthAxis ? size.width : size.height};
    return true;
  }

  template <typename T, auto Getter, bool XAxis>
  static bool ReadPointAxis(const void* object, KeyValue* out) {
    auto point = (static_cast<const T*>(object)->*Getter)();
    *out = KeyValue{XAxis ? point.x : point.y};
    return true;
  }

  // Rectangle roundness: the PAGX node carries a single float but tgfx exposes a 4-corner array, so
  // this cannot use WriteMixedFloat. Mix against the first corner and apply uniformly.
  static void WriteRectangleRoundness(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* rect = static_cast<tgfx::Rectangle*>(object);
    float current = rect->roundness()[0];
    rect->setRoundness(MixFloat(current, *v, mix));
  }

  static bool ReadRectangleRoundness(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::Rectangle*>(object)->roundness()[0]};
    return true;
  }

  std::shared_ptr<tgfx::Rectangle> convertRectangle(const Rectangle* node) {
    auto rect = tgfx::Rectangle::Make();
    rect->setPosition(ToTGFX(node->renderPosition()));
    auto size = node->renderSize();
    rect->setSize({size.width, size.height});
    rect->setRoundness(node->roundness);
    rect->setReversed(node->reversed);
    _result.binding.set(node, rect);
    _result.binding.setAccessor(
        node, "size.width",
        WriteSizeAxis<tgfx::Rectangle, &tgfx::Rectangle::size, &tgfx::Rectangle::setSize, true>,
        ReadSizeAxis<tgfx::Rectangle, &tgfx::Rectangle::size, true>);
    _result.binding.setAccessor(
        node, "size.height",
        WriteSizeAxis<tgfx::Rectangle, &tgfx::Rectangle::size, &tgfx::Rectangle::setSize, false>,
        ReadSizeAxis<tgfx::Rectangle, &tgfx::Rectangle::size, false>);
    _result.binding.setAccessor(node, "position.x",
                                WritePointAxis<tgfx::Rectangle, &tgfx::Rectangle::position,
                                               &tgfx::Rectangle::setPosition, true>,
                                ReadPointAxis<tgfx::Rectangle, &tgfx::Rectangle::position, true>);
    _result.binding.setAccessor(node, "position.y",
                                WritePointAxis<tgfx::Rectangle, &tgfx::Rectangle::position,
                                               &tgfx::Rectangle::setPosition, false>,
                                ReadPointAxis<tgfx::Rectangle, &tgfx::Rectangle::position, false>);
    _result.binding.setAccessor(node, "roundness", WriteRectangleRoundness, ReadRectangleRoundness);
    return rect;
  }

  std::shared_ptr<tgfx::Ellipse> convertEllipse(const Ellipse* node) {
    auto ellipse = tgfx::Ellipse::Make();
    ellipse->setPosition(ToTGFX(node->renderPosition()));
    auto size = node->renderSize();
    ellipse->setSize({size.width, size.height});
    ellipse->setReversed(node->reversed);
    _result.binding.set(node, ellipse);
    _result.binding.setAccessor(
        node, "size.width",
        WriteSizeAxis<tgfx::Ellipse, &tgfx::Ellipse::size, &tgfx::Ellipse::setSize, true>,
        ReadSizeAxis<tgfx::Ellipse, &tgfx::Ellipse::size, true>);
    _result.binding.setAccessor(
        node, "size.height",
        WriteSizeAxis<tgfx::Ellipse, &tgfx::Ellipse::size, &tgfx::Ellipse::setSize, false>,
        ReadSizeAxis<tgfx::Ellipse, &tgfx::Ellipse::size, false>);
    _result.binding.setAccessor(
        node, "position.x",
        WritePointAxis<tgfx::Ellipse, &tgfx::Ellipse::position, &tgfx::Ellipse::setPosition, true>,
        ReadPointAxis<tgfx::Ellipse, &tgfx::Ellipse::position, true>);
    _result.binding.setAccessor(
        node, "position.y",
        WritePointAxis<tgfx::Ellipse, &tgfx::Ellipse::position, &tgfx::Ellipse::setPosition, false>,
        ReadPointAxis<tgfx::Ellipse, &tgfx::Ellipse::position, false>);
    return ellipse;
  }

  std::shared_ptr<tgfx::Polystar> convertPolystar(const Polystar* node) {
    auto polystar = tgfx::Polystar::Make();
    polystar->setPosition(ToTGFX(node->renderPosition()));
    polystar->setPointCount(node->pointCount);
    polystar->setOuterRadius(node->renderOuterRadius());
    polystar->setInnerRadius(node->renderInnerRadius());
    polystar->setOuterRoundness(node->outerRoundness);
    polystar->setInnerRoundness(node->innerRoundness);
    polystar->setRotation(node->rotation);
    polystar->setReversed(node->reversed);
    if (node->type == PolystarType::Polygon) {
      polystar->setPolystarType(tgfx::PolystarType::Polygon);
    } else {
      polystar->setPolystarType(tgfx::PolystarType::Star);
    }
    _result.binding.set(node, polystar);
    _result.binding.setAccessor(node, "pointCount",
                                WriteMixedFloat<tgfx::Polystar, &tgfx::Polystar::pointCount,
                                                &tgfx::Polystar::setPointCount>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::pointCount>);
    _result.binding.setAccessor(node, "outerRadius",
                                WriteMixedFloat<tgfx::Polystar, &tgfx::Polystar::outerRadius,
                                                &tgfx::Polystar::setOuterRadius>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::outerRadius>);
    _result.binding.setAccessor(node, "innerRadius",
                                WriteMixedFloat<tgfx::Polystar, &tgfx::Polystar::innerRadius,
                                                &tgfx::Polystar::setInnerRadius>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::innerRadius>);
    _result.binding.setAccessor(node, "outerRoundness",
                                WriteMixedFloat<tgfx::Polystar, &tgfx::Polystar::outerRoundness,
                                                &tgfx::Polystar::setOuterRoundness>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::outerRoundness>);
    _result.binding.setAccessor(node, "innerRoundness",
                                WriteMixedFloat<tgfx::Polystar, &tgfx::Polystar::innerRoundness,
                                                &tgfx::Polystar::setInnerRoundness>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::innerRoundness>);
    _result.binding.setAccessor(
        node, "rotation",
        WriteMixedFloat<tgfx::Polystar, &tgfx::Polystar::rotation, &tgfx::Polystar::setRotation>,
        ReadScalar<tgfx::Polystar, &tgfx::Polystar::rotation>);
    _result.binding.setAccessor(node, "position.x",
                                WritePointAxis<tgfx::Polystar, &tgfx::Polystar::position,
                                               &tgfx::Polystar::setPosition, true>,
                                ReadPointAxis<tgfx::Polystar, &tgfx::Polystar::position, true>);
    _result.binding.setAccessor(node, "position.y",
                                WritePointAxis<tgfx::Polystar, &tgfx::Polystar::position,
                                               &tgfx::Polystar::setPosition, false>,
                                ReadPointAxis<tgfx::Polystar, &tgfx::Polystar::position, false>);
    return polystar;
  }

  tgfx::Path getScaledPath(const PathData* pathData, float scale) {
    PathCacheKey key = {pathData, scale};
    auto it = _scaledPathCache.find(key);
    if (it != _scaledPathCache.end()) {
      return it->second;
    }
    auto path = ToTGFX(*pathData);
    if (scale != 1.0f) {
      path.transform(tgfx::Matrix::MakeScale(scale));
    }
    _scaledPathCache[key] = path;
    return path;
  }

  std::shared_ptr<tgfx::ShapePath> convertPath(const Path* node) {
    auto shapePath = tgfx::ShapePath::Make();
    shapePath->setPosition(ToTGFX(node->renderPosition()));
    float scale = node->renderScale();
    if (node->data) {
      shapePath->setPath(getScaledPath(node->data, scale));
    }
    shapePath->setReversed(node->reversed);
    // Install a point-channel target so an animated CSS clip-path (contour mask) can morph this
    // path's geometry via "point{i}.x/.y" float channels. Seeded from the authored PathData; the
    // target rebuilds the tgfx::Path in place each time a coordinate channel is applied.
    if (node->data != nullptr && !node->data->isEmpty()) {
      auto target = std::unique_ptr<PathRuntimeTarget>(new PathRuntimeTarget());
      target->shapePath = shapePath;
      target->verbs = node->data->verbs();
      const auto& pts = node->data->points();
      target->points.reserve(pts.size());
      for (const auto& p : pts) {
        target->points.push_back(tgfx::Point::Make(p.x, p.y));
      }
      target->scale = scale;
      _result.binding.setTarget(node, std::move(target));
    }
    return shapePath;
  }

  static void WriteTextX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* text = static_cast<tgfx::Text*>(object);
    auto pos = text->position();
    pos.x = MixFloat(pos.x, *v, mix);
    text->setPosition(pos);
  }

  static void WriteTextY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* text = static_cast<tgfx::Text*>(object);
    auto pos = text->position();
    pos.y = MixFloat(pos.y, *v, mix);
    text->setPosition(pos);
  }

  static bool ReadTextX(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::Text*>(object)->position().x};
    return true;
  }

  static bool ReadTextY(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::Text*>(object)->position().y};
    return true;
  }

  std::shared_ptr<tgfx::Text> convertText(Text* node) {
    prepareTextBlobCached(node, tgfx::Matrix::I());
    auto textBlob = node->glyphData->textBlob;
    if (textBlob == nullptr) {
      return nullptr;
    }
    auto tgfxText = tgfx::Text::Make(textBlob, node->glyphData->anchors);
    if (tgfxText) {
      auto pos = node->renderPosition();
      tgfxText->setPosition(tgfx::Point::Make(pos.x, pos.y));
      // Install a TextRuntimeTarget so ViewModel/Animation writes to the text-shaping channels are
      // routed to a TextHolder (deferred reshape), while x / y keep the direct position writers.
      auto* target = static_cast<TextRuntimeTarget*>(
          _result.binding.setTarget(node, std::unique_ptr<RuntimeTarget>(new TextRuntimeTarget())));
      target->node = node;
      target->setObject(tgfxText);
      target->setWriter("x", WriteTextX);
      target->setReader("x", ReadTextX);
      target->setWriter("y", WriteTextY);
      target->setReader("y", ReadTextY);
      wireTextRuntime(node, target);
    }
    return tgfxText;
  }

  // Hook for wiring the runtime text-reshaping mechanism (TextHolder) onto a freshly built
  // tgfx::Text. The base (static) build does nothing: a static tree carries no ViewModel/Animation
  // drivers, so the shaping channels never fire. RuntimeLayerBuilderContext overrides this to
  // create/attach a TextHolder for the node, reading any active TextBox context from its own state.
  virtual void wireTextRuntime(Text* /*node*/, TextRuntimeTarget* /*target*/) {
  }

  std::shared_ptr<tgfx::FillStyle> convertFill(const Fill* node) {
    std::shared_ptr<tgfx::ColorSource> colorSource = nullptr;
    if (node->color) {
      colorSource = convertColorSource(node->color);
    }
    if (colorSource == nullptr) {
      // Image-backed fills drop out entirely until the underlying image arrives. Falling back to
      // an opaque SolidColor here would paint a black placeholder over every shape that uses an
      // ImagePattern before its runtimeImage is set via loadFileData; leaving the fill empty keeps
      // those shapes transparent until the image is ready.
      if (node->color && node->color->nodeType() == NodeType::ImagePattern) {
        return nullptr;
      }
      colorSource = tgfx::SolidColor::Make();
    }

    auto fill = tgfx::FillStyle::Make(colorSource);
    if (fill) {
      _result.binding.set(node, fill);
      if (node->color) {
        _result.binding.trackColorSource(node->color, node);
      }
      fill->setAlpha(node->alpha);
      if (node->blendMode != BlendMode::Normal) {
        fill->setBlendMode(ToTGFX(node->blendMode));
      }
      if (node->fillRule != FillRule::Winding) {
        fill->setFillRule(ToTGFX(node->fillRule));
      }
      if (node->placement != LayerPlacement::Background) {
        fill->setPlacement(ToTGFX(node->placement));
      }
      if (node->color && node->color->nodeType() == NodeType::SolidColor) {
        _result.binding.setAccessor(node, "color", WritePainterColor<tgfx::FillStyle>,
                                    ReadPainterColor<tgfx::FillStyle>);
      }
      _result.binding.setAccessor(node, "alpha",
                                  WritePainterAlphaTracked<tgfx::FillStyle, &tgfx::FillStyle::alpha,
                                                           &tgfx::FillStyle::setAlpha>,
                                  ReadScalar<tgfx::FillStyle, &tgfx::FillStyle::alpha>);
      _result.binding.setAccessor(node, "visible", WritePainterVisible<tgfx::FillStyle>,
                                  ReadPainterVisible<tgfx::FillStyle>);
    }
    return fill;
  }

  std::shared_ptr<tgfx::StrokeStyle> convertStroke(const Stroke* node) {
    std::shared_ptr<tgfx::ColorSource> colorSource = nullptr;
    if (node->color) {
      colorSource = convertColorSource(node->color);
    }
    if (colorSource == nullptr) {
      // Image-backed strokes drop out entirely until the underlying image arrives. Falling back
      // to an opaque SolidColor here would paint a black placeholder along every stroke that uses
      // an ImagePattern before its runtimeImage is set via loadFileData; leaving the stroke empty
      // keeps those shapes transparent until the image is ready, matching convertFill.
      if (node->color && node->color->nodeType() == NodeType::ImagePattern) {
        return nullptr;
      }
      colorSource = tgfx::SolidColor::Make();
    }

    auto stroke = tgfx::StrokeStyle::Make(colorSource);
    if (stroke == nullptr) {
      return nullptr;
    }
    _result.binding.set(node, stroke);
    if (node->color) {
      _result.binding.trackColorSource(node->color, node);
    }
    stroke->setStrokeWidth(node->width);
    stroke->setAlpha(node->alpha);
    stroke->setLineCap(ToTGFX(node->cap));
    stroke->setLineJoin(ToTGFX(node->join));
    stroke->setMiterLimit(node->miterLimit);
    if (!node->dashes.empty()) {
      stroke->setDashes(node->dashes);
      stroke->setDashOffset(node->dashOffset);
      stroke->setDashAdaptive(node->dashAdaptive);
    }
    if (node->blendMode != BlendMode::Normal) {
      stroke->setBlendMode(ToTGFX(node->blendMode));
    }
    if (node->align != StrokeAlign::Center) {
      stroke->setStrokeAlign(ToTGFX(node->align));
    }
    if (node->placement != LayerPlacement::Background) {
      stroke->setPlacement(ToTGFX(node->placement));
    }
    if (node->color && node->color->nodeType() == NodeType::SolidColor) {
      _result.binding.setAccessor(node, "color", WritePainterColor<tgfx::StrokeStyle>,
                                  ReadPainterColor<tgfx::StrokeStyle>);
    }
    _result.binding.setAccessor(node, "width",
                                WriteMixedFloat<tgfx::StrokeStyle, &tgfx::StrokeStyle::strokeWidth,
                                                &tgfx::StrokeStyle::setStrokeWidth>,
                                ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::strokeWidth>);
    _result.binding.setAccessor(
        node, "alpha",
        WritePainterAlphaTracked<tgfx::StrokeStyle, &tgfx::StrokeStyle::alpha,
                                 &tgfx::StrokeStyle::setAlpha>,
        ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::alpha>);
    _result.binding.setAccessor(node, "visible", WritePainterVisible<tgfx::StrokeStyle>,
                                ReadPainterVisible<tgfx::StrokeStyle>);
    _result.binding.setAccessor(node, "miterLimit",
                                WriteMixedFloat<tgfx::StrokeStyle, &tgfx::StrokeStyle::miterLimit,
                                                &tgfx::StrokeStyle::setMiterLimit>,
                                ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::miterLimit>);
    _result.binding.setAccessor(node, "dashOffset",
                                WriteMixedFloat<tgfx::StrokeStyle, &tgfx::StrokeStyle::dashOffset,
                                                &tgfx::StrokeStyle::setDashOffset>,
                                ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::dashOffset>);

    return stroke;
  }

  static void WriteSolidColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* solid = static_cast<tgfx::SolidColor*>(object);
    auto target = ToTGFX(*v);
    solid->setColor(MixTGFXColor(solid->color(), target, mix));
  }

  static void WriteImagePatternImage(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<std::shared_ptr<PAGImage>>(&value);
    if (v == nullptr) {
      return;
    }
    auto* pattern = static_cast<tgfx::ImagePattern*>(object);
    pattern->setImage(LayerBuilder::GetTGFXImage(*v));
  }

  static bool ReadImagePatternImage(const void* object, KeyValue* out) {
    auto image = static_cast<const tgfx::ImagePattern*>(object)->image();
    *out = KeyValue{MakeFrom(image)};
    return true;
  }

  static bool ReadSolidColor(const void* object, KeyValue* out) {
    auto c = static_cast<const tgfx::SolidColor*>(object)->color();
    // tgfx::Color is always sRGB, so the read-back color is reported in sRGB color space.
    *out = KeyValue{Color{c.red, c.green, c.blue, c.alpha}};
    return true;
  }

  template <typename PainterType>
  static void WritePainterColor(void* object, const KeyValue& value, float mix) {
    auto* painter = static_cast<PainterType*>(object);
    auto colorSource = painter->colorSource();
    auto* solid = static_cast<tgfx::SolidColor*>(colorSource.get());
    if (solid == nullptr) {
      return;
    }
    WriteSolidColor(solid, value, mix);
  }

  // Painter "visible" channel (spec 6.5 applyFill/applyStroke): false blanks the painter by
  // zeroing its alpha, true restores the authored node alpha. Alpha and visible are separate
  // channels — writing visible never rewrites the authored alpha source of truth.
  template <typename PainterType>
  static void WritePainterVisible(void* object, const KeyValue& value, float) {
    const auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    auto* painter = static_cast<PainterType*>(object);
    if (*v) {
      auto base = painterVisibleBaseAlpha(painter, painter->alpha(), false);
      painter->setAlpha(base);
    } else {
      painterVisibleBaseAlpha(painter, painter->alpha(), false);
      painter->setAlpha(0.0f);
    }
  }

  // The authored alpha is remembered in a side map keyed by the painter pointer because
  // LayerProperty carries no user storage; the alpha writer keeps it current so a later
  // visible=true restores the latest animated alpha, not a stale snapshot.
  static float painterVisibleBaseAlpha(void* painter, float currentAlpha, bool update) {
    auto& map = painterBaseAlphas();
    if (update || map.find(painter) == map.end()) {
      map[painter] = currentAlpha;
    }
    return map[painter];
  }

  static std::unordered_map<void*, float>& painterBaseAlphas() {
    static std::unordered_map<void*, float> map;
    return map;
  }

  template <typename PainterType>
  static bool ReadPainterVisible(const void* object, KeyValue* out) {
    auto* painter = const_cast<PainterType*>(static_cast<const PainterType*>(object));
    *out = KeyValue{painter->alpha() > 0.0f};
    return true;
  }

  // Wraps the painter alpha writer so the visible-channel side map tracks the newest alpha.
  template <typename PainterType, float (PainterType::*Getter)() const,
            void (PainterType::*Setter)(float)>
  static void WritePainterAlphaTracked(void* object, const KeyValue& value, float mix) {
    auto* painter = static_cast<PainterType*>(object);
    auto mixed = MixFloat((painter->*Getter)(), *std::get_if<float>(&value), mix);
    painterVisibleBaseAlpha(painter, mixed, true);
    (painter->*Setter)(mixed);
  }

  template <typename PainterType>
  static bool ReadPainterColor(const void* object, KeyValue* out) {
    auto* painter = static_cast<const PainterType*>(object);
    auto colorSource = painter->colorSource();
    auto* solid = static_cast<const tgfx::SolidColor*>(colorSource.get());
    if (solid == nullptr) {
      return false;
    }
    return ReadSolidColor(solid, out);
  }

  std::shared_ptr<tgfx::ColorSource> convertColorSource(const ColorSource* node) {
    if (!node) {
      return nullptr;
    }

    switch (node->nodeType()) {
      case NodeType::SolidColor: {
        auto solid = static_cast<const SolidColor*>(node);
        auto tgfxSolid = tgfx::SolidColor::Make(ToTGFX(solid->color));
        if (tgfxSolid) {
          _result.binding.set(solid, tgfxSolid);
          _result.binding.setAccessor(solid, "color", WriteSolidColor, ReadSolidColor);
        }
        return tgfxSolid;
      }
      case NodeType::LinearGradient: {
        auto grad = static_cast<const LinearGradient*>(node);
        return convertLinearGradient(grad);
      }
      case NodeType::RadialGradient: {
        auto grad = static_cast<const RadialGradient*>(node);
        return convertRadialGradient(grad);
      }
      case NodeType::ConicGradient: {
        auto grad = static_cast<const ConicGradient*>(node);
        return convertConicGradient(grad);
      }
      case NodeType::DiamondGradient: {
        auto grad = static_cast<const DiamondGradient*>(node);
        return convertDiamondGradient(grad);
      }
      case NodeType::ImagePattern: {
        auto pattern = static_cast<const ImagePattern*>(node);
        return convertImagePattern(pattern);
      }
      default:
        return nullptr;
    }
  }

  static RuntimeColorStop* GetColorStopBinding(void* object) {
    return static_cast<RuntimeColorStop*>(object);
  }

  static void WriteColorStopColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* stop = GetColorStopBinding(object);
    if (stop == nullptr || stop->gradient == nullptr) {
      return;
    }
    auto colors = stop->gradient->colors();
    if (stop->index >= colors.size()) {
      return;
    }
    auto target = ToTGFX(*v);
    colors[stop->index] = MixTGFXColor(colors[stop->index], target, mix);
    stop->gradient->setColors(std::move(colors));
  }

  static void WriteColorStopOffset(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* stop = GetColorStopBinding(object);
    if (stop == nullptr || stop->gradient == nullptr) {
      return;
    }
    auto positions = stop->gradient->positions();
    if (stop->index >= positions.size()) {
      return;
    }
    positions[stop->index] = MixFloat(positions[stop->index], *v, mix);
    stop->gradient->setPositions(std::move(positions));
  }

  static bool ReadColorStopColor(const void* object, KeyValue* out) {
    auto* stop = GetColorStopBinding(const_cast<void*>(object));
    if (stop == nullptr || stop->gradient == nullptr) {
      return false;
    }
    auto colors = stop->gradient->colors();
    if (stop->index >= colors.size()) {
      return false;
    }
    auto c = colors[stop->index];
    *out = KeyValue{Color{c.red, c.green, c.blue, c.alpha}};
    return true;
  }

  static bool ReadColorStopOffset(const void* object, KeyValue* out) {
    auto* stop = GetColorStopBinding(const_cast<void*>(object));
    if (stop == nullptr || stop->gradient == nullptr) {
      return false;
    }
    auto positions = stop->gradient->positions();
    if (stop->index >= positions.size()) {
      return false;
    }
    *out = KeyValue{positions[stop->index]};
    return true;
  }

  void extractGradientStops(const std::vector<ColorStop*>& colorStops,
                            std::vector<tgfx::Color>* colors, std::vector<float>* positions) {
    colors->reserve(colorStops.size());
    positions->reserve(colorStops.size());
    for (const auto* stop : colorStops) {
      colors->push_back(ToTGFX(stop->color));
      positions->push_back(stop->offset);
    }
    if (colors->empty()) {
      *colors = {tgfx::Color::Black(), tgfx::Color::White()};
      *positions = {0.0f, 1.0f};
    }
  }

  std::shared_ptr<tgfx::ColorSource> applyGradientProperties(
      std::shared_ptr<tgfx::Gradient> gradient, const Gradient* node,
      const std::vector<ColorStop*>& colorStops) {
    if (gradient) {
      _result.binding.set(node, gradient);
      for (size_t index = 0; index < colorStops.size(); index++) {
        auto stopBinding = std::make_shared<RuntimeColorStop>();
        stopBinding->gradient = gradient;
        stopBinding->index = index;
        _result.binding.set(colorStops[index], stopBinding);
        _result.binding.setAccessor(colorStops[index], "color", WriteColorStopColor,
                                    ReadColorStopColor);
        _result.binding.setAccessor(colorStops[index], "offset", WriteColorStopOffset,
                                    ReadColorStopOffset);
      }
      gradient->setFitsToGeometry(node->fitsToGeometry);
      if (!node->matrix.isIdentity()) {
        gradient->setMatrix(ToTGFX(node->matrix));
      }
    }

    return gradient;
  }

  std::shared_ptr<tgfx::ColorSource> convertLinearGradient(const LinearGradient* node) {
    std::vector<tgfx::Color> colors;
    std::vector<float> positions;
    extractGradientStops(node->colorStops, &colors, &positions);
    auto result = applyGradientProperties(
        tgfx::Gradient::MakeLinear(ToTGFX(node->startPoint), ToTGFX(node->endPoint), colors,
                                   positions),
        node, node->colorStops);
    if (result != nullptr) {
      _result.binding.setAccessor(
          node, "startPoint.x",
          WritePointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::startPoint,
                         &tgfx::LinearGradient::setStartPoint, true>,
          ReadPointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::startPoint, true>);
      _result.binding.setAccessor(
          node, "startPoint.y",
          WritePointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::startPoint,
                         &tgfx::LinearGradient::setStartPoint, false>,
          ReadPointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::startPoint, false>);
      _result.binding.setAccessor(
          node, "endPoint.x",
          WritePointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::endPoint,
                         &tgfx::LinearGradient::setEndPoint, true>,
          ReadPointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::endPoint, true>);
      _result.binding.setAccessor(
          node, "endPoint.y",
          WritePointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::endPoint,
                         &tgfx::LinearGradient::setEndPoint, false>,
          ReadPointAxis<tgfx::LinearGradient, &tgfx::LinearGradient::endPoint, false>);
    }
    return result;
  }

  std::shared_ptr<tgfx::ColorSource> convertRadialGradient(const RadialGradient* node) {
    std::vector<tgfx::Color> colors;
    std::vector<float> positions;
    extractGradientStops(node->colorStops, &colors, &positions);
    auto result = applyGradientProperties(
        tgfx::Gradient::MakeRadial(ToTGFX(node->center), node->radius, colors, positions), node,
        node->colorStops);
    if (result != nullptr) {
      _result.binding.setAccessor(
          node, "center.x",
          WritePointAxis<tgfx::RadialGradient, &tgfx::RadialGradient::center,
                         &tgfx::RadialGradient::setCenter, true>,
          ReadPointAxis<tgfx::RadialGradient, &tgfx::RadialGradient::center, true>);
      _result.binding.setAccessor(
          node, "center.y",
          WritePointAxis<tgfx::RadialGradient, &tgfx::RadialGradient::center,
                         &tgfx::RadialGradient::setCenter, false>,
          ReadPointAxis<tgfx::RadialGradient, &tgfx::RadialGradient::center, false>);
      _result.binding.setAccessor(
          node, "radius",
          WriteMixedFloat<tgfx::RadialGradient, &tgfx::RadialGradient::radius,
                          &tgfx::RadialGradient::setRadius>,
          ReadScalar<tgfx::RadialGradient, &tgfx::RadialGradient::radius>);
    }
    return result;
  }

  std::shared_ptr<tgfx::ColorSource> convertConicGradient(const ConicGradient* node) {
    std::vector<tgfx::Color> colors;
    std::vector<float> positions;
    extractGradientStops(node->colorStops, &colors, &positions);
    auto result =
        applyGradientProperties(tgfx::Gradient::MakeConic(ToTGFX(node->center), node->startAngle,
                                                          node->endAngle, colors, positions),
                                node, node->colorStops);
    if (result != nullptr) {
      _result.binding.setAccessor(
          node, "center.x",
          WritePointAxis<tgfx::ConicGradient, &tgfx::ConicGradient::center,
                         &tgfx::ConicGradient::setCenter, true>,
          ReadPointAxis<tgfx::ConicGradient, &tgfx::ConicGradient::center, true>);
      _result.binding.setAccessor(
          node, "center.y",
          WritePointAxis<tgfx::ConicGradient, &tgfx::ConicGradient::center,
                         &tgfx::ConicGradient::setCenter, false>,
          ReadPointAxis<tgfx::ConicGradient, &tgfx::ConicGradient::center, false>);
      _result.binding.setAccessor(
          node, "startAngle",
          WriteMixedFloat<tgfx::ConicGradient, &tgfx::ConicGradient::startAngle,
                          &tgfx::ConicGradient::setStartAngle>,
          ReadScalar<tgfx::ConicGradient, &tgfx::ConicGradient::startAngle>);
      _result.binding.setAccessor(
          node, "endAngle",
          WriteMixedFloat<tgfx::ConicGradient, &tgfx::ConicGradient::endAngle,
                          &tgfx::ConicGradient::setEndAngle>,
          ReadScalar<tgfx::ConicGradient, &tgfx::ConicGradient::endAngle>);
    }
    return result;
  }

  std::shared_ptr<tgfx::ColorSource> convertDiamondGradient(const DiamondGradient* node) {
    std::vector<tgfx::Color> colors;
    std::vector<float> positions;
    extractGradientStops(node->colorStops, &colors, &positions);
    auto result = applyGradientProperties(
        tgfx::Gradient::MakeDiamond(ToTGFX(node->center), node->radius, colors, positions), node,
        node->colorStops);
    if (result != nullptr) {
      _result.binding.setAccessor(
          node, "center.x",
          WritePointAxis<tgfx::DiamondGradient, &tgfx::DiamondGradient::center,
                         &tgfx::DiamondGradient::setCenter, true>,
          ReadPointAxis<tgfx::DiamondGradient, &tgfx::DiamondGradient::center, true>);
      _result.binding.setAccessor(
          node, "center.y",
          WritePointAxis<tgfx::DiamondGradient, &tgfx::DiamondGradient::center,
                         &tgfx::DiamondGradient::setCenter, false>,
          ReadPointAxis<tgfx::DiamondGradient, &tgfx::DiamondGradient::center, false>);
      _result.binding.setAccessor(
          node, "radius",
          WriteMixedFloat<tgfx::DiamondGradient, &tgfx::DiamondGradient::radius,
                          &tgfx::DiamondGradient::setRadius>,
          ReadScalar<tgfx::DiamondGradient, &tgfx::DiamondGradient::radius>);
    }
    return result;
  }

  std::shared_ptr<tgfx::ColorSource> convertImagePattern(const ImagePattern* node) {
    if (!node || node->image == nullptr) {
      return nullptr;
    }

    auto imageNode = node->image;
    // Sequence images (spec 6.6.1): the frame source is the SequencePlayer, not the static
    // decode cache. The first frame seeds the pattern; the scene refreshes it per draw.
    if (imageNode->isSequence) {
      auto player = SequencePlayer::Make(imageNode);
      if (player != nullptr) {
        auto sequenceImage = player->frameAt(0.0);
        if (sequenceImage != nullptr) {
          auto sampling = tgfx::SamplingOptions(ToTGFX(node->filterMode), ToTGFX(node->mipmapMode));
          auto sequencePattern = tgfx::ImagePattern::Make(sequenceImage, ToTGFX(node->tileModeX),
                                                          ToTGFX(node->tileModeY), sampling);
          if (sequencePattern != nullptr) {
            sequencePattern->setScaleMode(ToTGFX(node->scaleMode));
            _result.binding.sequencePatterns.push_back({sequencePattern.get(), std::move(player)});
            return sequencePattern;
          }
        }
      }
      return nullptr;
    }
    auto image = getOrCreateImage(imageNode);
    if (!image) {
      // Image data is missing for this node (never loaded or decode failed); paint nothing
      // rather than falling back to an opaque color that would be visibly wrong.
      return nullptr;
    }
    _result.binding.set(imageNode, image);

    auto sampling = tgfx::SamplingOptions(ToTGFX(node->filterMode), ToTGFX(node->mipmapMode));
    auto pattern =
        tgfx::ImagePattern::Make(image, ToTGFX(node->tileModeX), ToTGFX(node->tileModeY), sampling);
    if (pattern) {
      _result.binding.set(node, pattern);
      // Two-way capable: ReadImagePatternImage wraps the pattern's current tgfx::Image in a fresh
      // PAGImage, so DataBindRuntime::syncBack compares the underlying tgfx::Image (not the wrapper
      // identity) to decide whether the image actually changed before writing it back.
      _result.binding.setAccessor(node, "image", WriteImagePatternImage, ReadImagePatternImage);
      if (imageNode) {
        _result.binding.trackImage(imageNode, node);
      }
      pattern->setScaleMode(ToTGFX(node->scaleMode));
      if (imageNode->logicalWidth > 0) {
        // v4 decode metadata (design §4.5): the stored bitmap is crop(original) scaled by
        // scaleFactor. Map stored pixels back into the pattern's logical image space first —
        // scale by 1/scaleFactor, then translate by the crop origin (old-PAG semantics) — and
        // let the user matrix apply on top of that, so the pattern behaves exactly like the
        // original full-resolution image.
        tgfx::Matrix matrix = ToTGFX(node->matrix);
        matrix.postTranslate(imageNode->offsetX, imageNode->offsetY);
        matrix.postScale(1.0f / imageNode->scaleFactor, 1.0f / imageNode->scaleFactor);
        pattern->setMatrix(matrix);
      } else if (!node->matrix.isIdentity()) {
        pattern->setMatrix(ToTGFX(node->matrix));
      }
    }

    return pattern;
  }

  std::shared_ptr<tgfx::Image> getOrCreateImage(const Image* imageNode) {
    auto it = _imageCache.find(imageNode);
    if (it != _imageCache.end()) {
      return it->second;
    }
    // Resolution chain. Two camps of sources exist:
    //   1. Host-supplied texture-backed images (from PAGImage::MakeFromTexture): already mipmapped
    //      at upload time by the host. Re-wrapping with makeMipmapped(true) would force tgfx to
    //      allocate a parallel mipmapped texture and copy the pixels. Use as-is.
    //   2. CPU-decoded images (encoded data, file path, data URI): produced lazily by tgfx
    //      codecs. Wrap with makeMipmapped(true) so subsequent sampling at non-1:1 scales does
    //      not re-decode at every zoom level.
    std::shared_ptr<tgfx::Image> image = nullptr;
    // Priority 1: a host-supplied ready image on the node (PAGXDocument::loadFileData(path, image)).
    auto runtimeImage = LayerBuilder::GetNodeRuntimeImage(imageNode);
    if (runtimeImage != nullptr) {
      image = LayerBuilder::GetTGFXImage(runtimeImage);
    }
    // Priority 2: fallback to standard decoding chain.
    if (!image) {
      if (imageNode->data) {
        image = tgfx::Image::MakeFromEncoded(ToTGFXData(imageNode->data));
      } else if (imageNode->filePath.find("data:") == 0) {
        image = ImageFromDataURI(imageNode->filePath);
      } else if (!imageNode->filePath.empty()) {
        image = tgfx::Image::MakeFromFile(imageNode->filePath);
      }
    }
    if (image && !image->isTextureBacked()) {
      image = image->makeMipmapped(true);
    }
    // Only memoize successful results. A null entry would cache the absence of a host-provided
    // image forever, so a later loadFileData() update would never take effect after invalidation.
    if (image) {
      _imageCache[imageNode] = image;
    }
    return image;
  }

  std::shared_ptr<tgfx::TrimPath> convertTrimPath(const TrimPath* node) {
    auto trim = tgfx::TrimPath::Make();
    trim->setStart(node->start);
    trim->setEnd(node->end);
    trim->setOffset(node->offset);
    if (node->type == TrimType::Continuous) {
      trim->setTrimType(tgfx::TrimPathType::Continuous);
    }
    _result.binding.set(node, trim);
    _result.binding.setAccessor(
        node, "start",
        WriteMixedFloat<tgfx::TrimPath, &tgfx::TrimPath::start, &tgfx::TrimPath::setStart>,
        ReadScalar<tgfx::TrimPath, &tgfx::TrimPath::start>);
    _result.binding.setAccessor(
        node, "end", WriteMixedFloat<tgfx::TrimPath, &tgfx::TrimPath::end, &tgfx::TrimPath::setEnd>,
        ReadScalar<tgfx::TrimPath, &tgfx::TrimPath::end>);
    _result.binding.setAccessor(
        node, "offset",
        WriteMixedFloat<tgfx::TrimPath, &tgfx::TrimPath::offset, &tgfx::TrimPath::setOffset>,
        ReadScalar<tgfx::TrimPath, &tgfx::TrimPath::offset>);
    return trim;
  }

  std::shared_ptr<tgfx::TextPath> convertTextPath(const TextPath* node) {
    auto textPath = tgfx::TextPath::Make();
    if (node->path != nullptr) {
      auto path = getScaledPath(node->path, node->renderScale());
      auto pos = node->renderPosition();
      if (pos.x != 0 || pos.y != 0) {
        path.transform(tgfx::Matrix::MakeTrans(pos.x, pos.y));
      }
      textPath->setPath(std::move(path));
    }
    textPath->setBaselineOrigin(ToTGFX(node->renderBaselineOrigin()));
    textPath->setBaselineAngle(node->baselineAngle);
    textPath->setFirstMargin(node->firstMargin);
    textPath->setLastMargin(node->lastMargin);
    textPath->setPerpendicular(node->perpendicular);
    textPath->setReversed(node->reversed);
    textPath->setForceAlignment(node->forceAlignment);
    return textPath;
  }

  std::shared_ptr<tgfx::RoundCorner> convertRoundCorner(const RoundCorner* node) {
    auto round = tgfx::RoundCorner::Make();
    round->setRadius(node->radius);
    _result.binding.set(node, round);
    _result.binding.setAccessor(node, "radius",
                                WriteMixedFloat<tgfx::RoundCorner, &tgfx::RoundCorner::radius,
                                                &tgfx::RoundCorner::setRadius>,
                                ReadScalar<tgfx::RoundCorner, &tgfx::RoundCorner::radius>);
    return round;
  }

  std::shared_ptr<tgfx::MergePath> convertMergePath(const MergePath* node) {
    auto merge = tgfx::MergePath::Make();
    if (node->mode != MergePathMode::Append) {
      merge->setMode(ToTGFX(node->mode));
    }
    return merge;
  }

  std::shared_ptr<tgfx::Repeater> convertRepeater(const Repeater* node) {
    auto repeater = tgfx::Repeater::Make();
    repeater->setCopies(node->copies);
    repeater->setOffset(node->offset);
    repeater->setOrder(ToTGFX(node->order));
    repeater->setAnchor(ToTGFX(node->anchor));
    repeater->setPosition(ToTGFX(node->position));
    repeater->setRotation(node->rotation);
    repeater->setScale(ToTGFX(node->scale));
    repeater->setStartAlpha(node->startAlpha);
    repeater->setEndAlpha(node->endAlpha);
    _result.binding.set(node, repeater);
    _result.binding.setAccessor(
        node, "copies",
        WriteMixedFloat<tgfx::Repeater, &tgfx::Repeater::copies, &tgfx::Repeater::setCopies>,
        ReadScalar<tgfx::Repeater, &tgfx::Repeater::copies>);
    _result.binding.setAccessor(
        node, "offset",
        WriteMixedFloat<tgfx::Repeater, &tgfx::Repeater::offset, &tgfx::Repeater::setOffset>,
        ReadScalar<tgfx::Repeater, &tgfx::Repeater::offset>);
    _result.binding.setAccessor(
        node, "rotation",
        WriteMixedFloat<tgfx::Repeater, &tgfx::Repeater::rotation, &tgfx::Repeater::setRotation>,
        ReadScalar<tgfx::Repeater, &tgfx::Repeater::rotation>);
    _result.binding.setAccessor(node, "startAlpha",
                                WriteMixedFloat<tgfx::Repeater, &tgfx::Repeater::startAlpha,
                                                &tgfx::Repeater::setStartAlpha>,
                                ReadScalar<tgfx::Repeater, &tgfx::Repeater::startAlpha>);
    _result.binding.setAccessor(
        node, "endAlpha",
        WriteMixedFloat<tgfx::Repeater, &tgfx::Repeater::endAlpha, &tgfx::Repeater::setEndAlpha>,
        ReadScalar<tgfx::Repeater, &tgfx::Repeater::endAlpha>);
    _result.binding.setAccessor(
        node, "anchor.x",
        WritePointAxis<tgfx::Repeater, &tgfx::Repeater::anchor, &tgfx::Repeater::setAnchor, true>,
        ReadPointAxis<tgfx::Repeater, &tgfx::Repeater::anchor, true>);
    _result.binding.setAccessor(
        node, "anchor.y",
        WritePointAxis<tgfx::Repeater, &tgfx::Repeater::anchor, &tgfx::Repeater::setAnchor, false>,
        ReadPointAxis<tgfx::Repeater, &tgfx::Repeater::anchor, false>);
    _result.binding.setAccessor(node, "position.x",
                                WritePointAxis<tgfx::Repeater, &tgfx::Repeater::position,
                                               &tgfx::Repeater::setPosition, true>,
                                ReadPointAxis<tgfx::Repeater, &tgfx::Repeater::position, true>);
    _result.binding.setAccessor(node, "position.y",
                                WritePointAxis<tgfx::Repeater, &tgfx::Repeater::position,
                                               &tgfx::Repeater::setPosition, false>,
                                ReadPointAxis<tgfx::Repeater, &tgfx::Repeater::position, false>);
    _result.binding.setAccessor(
        node, "scale.x",
        WritePointAxis<tgfx::Repeater, &tgfx::Repeater::scale, &tgfx::Repeater::setScale, true>,
        ReadPointAxis<tgfx::Repeater, &tgfx::Repeater::scale, true>);
    _result.binding.setAccessor(
        node, "scale.y",
        WritePointAxis<tgfx::Repeater, &tgfx::Repeater::scale, &tgfx::Repeater::setScale, false>,
        ReadPointAxis<tgfx::Repeater, &tgfx::Repeater::scale, false>);
    return repeater;
  }

  // TextModifier optional paint channels: animating sets the optional to the mixed value, blending
  // against the current value when present and against the target alone when unset.
  static void WriteTextModifierFillColor(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* modifier = static_cast<tgfx::TextModifier*>(object);
    auto target = ToTGFX(*v);
    auto current = modifier->fillColor();
    modifier->setFillColor(current.has_value() ? MixTGFXColor(*current, target, mix) : target);
  }

  static void WriteTextModifierStrokeColor(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* modifier = static_cast<tgfx::TextModifier*>(object);
    auto target = ToTGFX(*v);
    auto current = modifier->strokeColor();
    modifier->setStrokeColor(current.has_value() ? MixTGFXColor(*current, target, mix) : target);
  }

  static void WriteTextModifierStrokeWidth(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* modifier = static_cast<tgfx::TextModifier*>(object);
    auto current = modifier->strokeWidth();
    modifier->setStrokeWidth(current.has_value() ? MixFloat(*current, *v, mix) : *v);
  }

  // Optional-valued TextModifier readers: report the resolved value, or return false when the
  // optional is unset so syncBack skips the channel (an unset paint property has no value to flow
  // back into the ViewModel, and reporting a fabricated default would clobber the source).
  static bool ReadTextModifierFillColor(const void* object, KeyValue* out) {
    auto c = static_cast<const tgfx::TextModifier*>(object)->fillColor();
    if (!c.has_value()) {
      return false;
    }
    *out = KeyValue{Color{c->red, c->green, c->blue, c->alpha}};
    return true;
  }

  static bool ReadTextModifierStrokeColor(const void* object, KeyValue* out) {
    auto c = static_cast<const tgfx::TextModifier*>(object)->strokeColor();
    if (!c.has_value()) {
      return false;
    }
    *out = KeyValue{Color{c->red, c->green, c->blue, c->alpha}};
    return true;
  }

  static bool ReadTextModifierStrokeWidth(const void* object, KeyValue* out) {
    auto w = static_cast<const tgfx::TextModifier*>(object)->strokeWidth();
    if (!w.has_value()) {
      return false;
    }
    *out = KeyValue{*w};
    return true;
  }

  std::shared_ptr<tgfx::TextModifier> convertTextModifier(const TextModifier* node) {
    auto modifier = tgfx::TextModifier::Make();

    // Convert transform properties
    modifier->setAnchor(ToTGFX(node->anchor));
    modifier->setPosition(ToTGFX(node->position));
    modifier->setRotation(node->rotation);
    modifier->setScale(ToTGFX(node->scale));
    modifier->setSkew(node->skew);
    modifier->setSkewAxis(node->skewAxis);
    modifier->setAlpha(node->alpha);

    // Convert tracking properties
    modifier->setTrackingBefore(node->trackingBefore);
    modifier->setTrackingAfter(node->trackingAfter);
    modifier->setTrackingJustify(node->trackingJustify);

    // Convert paint properties
    if (node->fillColor.has_value()) {
      modifier->setFillColor(ToTGFX(node->fillColor.value()));
    }
    if (node->strokeColor.has_value()) {
      modifier->setStrokeColor(ToTGFX(node->strokeColor.value()));
    }
    if (node->strokeWidth.has_value()) {
      modifier->setStrokeWidth(node->strokeWidth.value());
    }

    _result.binding.set(node, modifier);
    _result.binding.setAccessor(node, "rotation",
                                WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::rotation,
                                                &tgfx::TextModifier::setRotation>,
                                ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::rotation>);
    _result.binding.setAccessor(node, "skew",
                                WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::skew,
                                                &tgfx::TextModifier::setSkew>,
                                ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::skew>);
    _result.binding.setAccessor(node, "skewAxis",
                                WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::skewAxis,
                                                &tgfx::TextModifier::setSkewAxis>,
                                ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::skewAxis>);
    _result.binding.setAccessor(
        node, "trackingBefore",
        WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::trackingBefore,
                        &tgfx::TextModifier::setTrackingBefore>,
        ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::trackingBefore>);
    _result.binding.setAccessor(
        node, "trackingAfter",
        WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::trackingAfter,
                        &tgfx::TextModifier::setTrackingAfter>,
        ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::trackingAfter>);
    _result.binding.setAccessor(
        node, "trackingJustify",
        WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::trackingJustify,
                        &tgfx::TextModifier::setTrackingJustify>,
        ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::trackingJustify>);
    _result.binding.setAccessor(node, "alpha",
                                WriteMixedFloat<tgfx::TextModifier, &tgfx::TextModifier::alpha,
                                                &tgfx::TextModifier::setAlpha>,
                                ReadScalar<tgfx::TextModifier, &tgfx::TextModifier::alpha>);
    _result.binding.setAccessor(
        node, "anchor.x",
        WritePointAxis<tgfx::TextModifier, &tgfx::TextModifier::anchor,
                       &tgfx::TextModifier::setAnchor, true>,
        ReadPointAxis<tgfx::TextModifier, &tgfx::TextModifier::anchor, true>);
    _result.binding.setAccessor(
        node, "anchor.y",
        WritePointAxis<tgfx::TextModifier, &tgfx::TextModifier::anchor,
                       &tgfx::TextModifier::setAnchor, false>,
        ReadPointAxis<tgfx::TextModifier, &tgfx::TextModifier::anchor, false>);
    _result.binding.setAccessor(
        node, "position.x",
        WritePointAxis<tgfx::TextModifier, &tgfx::TextModifier::position,
                       &tgfx::TextModifier::setPosition, true>,
        ReadPointAxis<tgfx::TextModifier, &tgfx::TextModifier::position, true>);
    _result.binding.setAccessor(
        node, "position.y",
        WritePointAxis<tgfx::TextModifier, &tgfx::TextModifier::position,
                       &tgfx::TextModifier::setPosition, false>,
        ReadPointAxis<tgfx::TextModifier, &tgfx::TextModifier::position, false>);
    _result.binding.setAccessor(
        node, "scale.x",
        WritePointAxis<tgfx::TextModifier, &tgfx::TextModifier::scale,
                       &tgfx::TextModifier::setScale, true>,
        ReadPointAxis<tgfx::TextModifier, &tgfx::TextModifier::scale, true>);
    _result.binding.setAccessor(
        node, "scale.y",
        WritePointAxis<tgfx::TextModifier, &tgfx::TextModifier::scale,
                       &tgfx::TextModifier::setScale, false>,
        ReadPointAxis<tgfx::TextModifier, &tgfx::TextModifier::scale, false>);
    _result.binding.setAccessor(node, "fillColor", WriteTextModifierFillColor,
                                ReadTextModifierFillColor);
    _result.binding.setAccessor(node, "strokeColor", WriteTextModifierStrokeColor,
                                ReadTextModifierStrokeColor);
    _result.binding.setAccessor(node, "strokeWidth", WriteTextModifierStrokeWidth,
                                ReadTextModifierStrokeWidth);

    // Convert selectors
    std::vector<std::shared_ptr<tgfx::TextSelector>> tgfxSelectors;
    tgfxSelectors.reserve(node->selectors.size());
    for (const auto* selector : node->selectors) {
      if (selector->nodeType() == NodeType::RangeSelector) {
        auto rangeSelector = static_cast<const RangeSelector*>(selector);
        auto tgfxSelector = std::make_shared<tgfx::RangeSelector>();
        tgfxSelector->setStart(rangeSelector->start);
        tgfxSelector->setEnd(rangeSelector->end);
        tgfxSelector->setOffset(rangeSelector->offset);
        tgfxSelector->setUnit(ToTGFX(rangeSelector->unit));
        tgfxSelector->setShape(ToTGFX(rangeSelector->shape));
        tgfxSelector->setEaseIn(rangeSelector->easeIn);
        tgfxSelector->setEaseOut(rangeSelector->easeOut);
        tgfxSelector->setMode(ToTGFX(rangeSelector->mode));
        tgfxSelector->setWeight(rangeSelector->weight);
        tgfxSelector->setRandomOrder(rangeSelector->randomOrder);
        tgfxSelector->setRandomSeed(static_cast<uint16_t>(rangeSelector->randomSeed));
        _result.binding.set(rangeSelector, tgfxSelector);
        _result.binding.setAccessor(
            rangeSelector, "start",
            WriteMixedFloat<tgfx::RangeSelector, &tgfx::RangeSelector::start,
                            &tgfx::RangeSelector::setStart>,
            ReadScalar<tgfx::RangeSelector, &tgfx::RangeSelector::start>);
        _result.binding.setAccessor(rangeSelector, "end",
                                    WriteMixedFloat<tgfx::RangeSelector, &tgfx::RangeSelector::end,
                                                    &tgfx::RangeSelector::setEnd>,
                                    ReadScalar<tgfx::RangeSelector, &tgfx::RangeSelector::end>);
        _result.binding.setAccessor(
            rangeSelector, "offset",
            WriteMixedFloat<tgfx::RangeSelector, &tgfx::RangeSelector::offset,
                            &tgfx::RangeSelector::setOffset>,
            ReadScalar<tgfx::RangeSelector, &tgfx::RangeSelector::offset>);
        _result.binding.setAccessor(
            rangeSelector, "easeIn",
            WriteMixedFloat<tgfx::RangeSelector, &tgfx::RangeSelector::easeIn,
                            &tgfx::RangeSelector::setEaseIn>,
            ReadScalar<tgfx::RangeSelector, &tgfx::RangeSelector::easeIn>);
        _result.binding.setAccessor(
            rangeSelector, "easeOut",
            WriteMixedFloat<tgfx::RangeSelector, &tgfx::RangeSelector::easeOut,
                            &tgfx::RangeSelector::setEaseOut>,
            ReadScalar<tgfx::RangeSelector, &tgfx::RangeSelector::easeOut>);
        _result.binding.setAccessor(
            rangeSelector, "weight",
            WriteMixedFloat<tgfx::RangeSelector, &tgfx::RangeSelector::weight,
                            &tgfx::RangeSelector::setWeight>,
            ReadScalar<tgfx::RangeSelector, &tgfx::RangeSelector::weight>);
        tgfxSelectors.push_back(tgfxSelector);
      }
    }
    modifier->setSelectors(std::move(tgfxSelectors));

    return modifier;
  }

  // Converts a TextBox. The base (static) build renders it as a plain Group; no shared TextHolder
  // is needed because a static tree is never re-shaped. RuntimeLayerBuilderContext overrides this
  // to build a shared TextHolder + per-child coordinate context and thread it through convertGroup.
  // The migrated legacy text background: a path of merged per-line rounded rectangles built by
  // the layout (stored on the first child Text), painted below the glyphs. Styles paint backward
  // within a group, so the background's own FillStyle only reaches the background shape.
  std::shared_ptr<tgfx::VectorGroup> wrapTextBoxBackground(
      const TextBox* node, std::shared_ptr<tgfx::VectorGroup> group) {
    if (group == nullptr || node->elements.empty()) {
      return group;
    }
    std::vector<Text*> childText = {};
    TextLayout::CollectTextElements(node->elements, childText);
    if (childText.empty() || childText[0] == nullptr || childText[0]->glyphData == nullptr ||
        childText[0]->glyphData->backgroundPath == nullptr ||
        childText[0]->backgroundAlpha <= 0.0f) {
      return group;
    }
    auto* text = childText[0];
    auto shape = tgfx::ShapePath::Make();
    auto solid = tgfx::SolidColor::Make(ToTGFX(text->backgroundColor));
    auto fill = tgfx::FillStyle::Make(solid);
    if (shape == nullptr || solid == nullptr || fill == nullptr) {
      return group;
    }
    shape->setPath(*text->glyphData->backgroundPath);
    fill->setAlpha(text->backgroundAlpha);
    // Painters capture every geometry accumulated in their own context, and a group's geometries
    // merge into the parent context after the group applies. Sibling groups keep the background
    // geometry out of the text painters' capture scope and vice versa; a flat list would let the
    // text's painters re-paint the background shape. Both siblings live INSIDE the TextBox group:
    // the background path is in the box's local coordinates, so it must ride the box transform
    // (position, rotation, ...) that the group carries and its bound channels animate.
    std::vector<std::shared_ptr<tgfx::VectorElement>> backgroundElements = {};
    backgroundElements.push_back(shape);
    backgroundElements.push_back(fill);
    auto backgroundGroup = tgfx::VectorGroup::Make();
    backgroundGroup->setElements(std::move(backgroundElements));
    auto contentGroup = tgfx::VectorGroup::Make();
    contentGroup->setElements(group->elements());
    std::vector<std::shared_ptr<tgfx::VectorElement>> boxElements = {};
    boxElements.push_back(backgroundGroup);
    boxElements.push_back(contentGroup);
    group->setElements(std::move(boxElements));
    return group;
  }

  virtual std::shared_ptr<tgfx::VectorGroup> convertTextBox(const TextBox* node) {
    return wrapTextBoxBackground(node, convertGroup(node));
  }

  std::shared_ptr<tgfx::VectorGroup> convertGroup(const Group* node) {
    auto group = tgfx::VectorGroup::Make();
    std::vector<std::shared_ptr<tgfx::VectorElement>> elements;
    elements.reserve(node->elements.size());

    for (const auto& element : node->elements) {
      // Skip empty TextBox modifier (no children) - layout has been baked into GlyphRun positions
      // by TextLayout. TextBox with children is rendered as a Group.
      if (element->nodeType() == NodeType::TextBox) {
        auto* textBox = static_cast<const TextBox*>(element);
        if (textBox->elements.empty()) {
          continue;
        }
      }

      auto tgfxElement = convertVectorElement(element);
      if (tgfxElement) {
        elements.push_back(tgfxElement);
      }
    }

    group->setElements(std::move(elements));

    // Apply transform properties
    if (node->anchor.x != 0 || node->anchor.y != 0) {
      group->setAnchor(ToTGFX(node->anchor));
    }
    auto renderPos = node->renderPosition();
    if (renderPos.x != 0 || renderPos.y != 0) {
      group->setPosition(ToTGFX(renderPos));
    }
    if (node->scale.x != 1 || node->scale.y != 1) {
      group->setScale(ToTGFX(node->scale));
    }
    if (node->rotation != 0) {
      group->setRotation(node->rotation);
    }
    if (node->alpha != 1) {
      group->setAlpha(node->alpha);
    }
    if (node->skew != 0) {
      group->setSkew(node->skew);
    }
    if (node->skewAxis != 0) {
      group->setSkewAxis(node->skewAxis);
    }

    // Register transform channels. Group and TextBox share these; the node pointer is the source
    // node passed in (TextBox passes itself), so animation targets resolve to the right binding.
    _result.binding.set(node, group);
    _result.binding.setAccessor(node, "rotation",
                                WriteMixedFloat<tgfx::VectorGroup, &tgfx::VectorGroup::rotation,
                                                &tgfx::VectorGroup::setRotation>,
                                ReadScalar<tgfx::VectorGroup, &tgfx::VectorGroup::rotation>);
    _result.binding.setAccessor(
        node, "alpha",
        WriteMixedFloat<tgfx::VectorGroup, &tgfx::VectorGroup::alpha, &tgfx::VectorGroup::setAlpha>,
        ReadScalar<tgfx::VectorGroup, &tgfx::VectorGroup::alpha>);
    _result.binding.setAccessor(
        node, "skew",
        WriteMixedFloat<tgfx::VectorGroup, &tgfx::VectorGroup::skew, &tgfx::VectorGroup::setSkew>,
        ReadScalar<tgfx::VectorGroup, &tgfx::VectorGroup::skew>);
    _result.binding.setAccessor(node, "skewAxis",
                                WriteMixedFloat<tgfx::VectorGroup, &tgfx::VectorGroup::skewAxis,
                                                &tgfx::VectorGroup::setSkewAxis>,
                                ReadScalar<tgfx::VectorGroup, &tgfx::VectorGroup::skewAxis>);
    _result.binding.setAccessor(node, "anchor.x",
                                WritePointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::anchor,
                                               &tgfx::VectorGroup::setAnchor, true>,
                                ReadPointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::anchor, true>);
    _result.binding.setAccessor(
        node, "anchor.y",
        WritePointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::anchor, &tgfx::VectorGroup::setAnchor,
                       false>,
        ReadPointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::anchor, false>);
    _result.binding.setAccessor(
        node, "position.x",
        WritePointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::position,
                       &tgfx::VectorGroup::setPosition, true>,
        ReadPointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::position, true>);
    _result.binding.setAccessor(
        node, "position.y",
        WritePointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::position,
                       &tgfx::VectorGroup::setPosition, false>,
        ReadPointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::position, false>);
    _result.binding.setAccessor(node, "scale.x",
                                WritePointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::scale,
                                               &tgfx::VectorGroup::setScale, true>,
                                ReadPointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::scale, true>);
    _result.binding.setAccessor(node, "scale.y",
                                WritePointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::scale,
                                               &tgfx::VectorGroup::setScale, false>,
                                ReadPointAxis<tgfx::VectorGroup, &tgfx::VectorGroup::scale, false>);

    return group;
  }

  void applyLayerAttributes(const Layer* node, tgfx::Layer* layer) {
    // A refresh that cleared the mask must drop any inverted-mask registration for this host;
    // otherwise the per-frame pass could restore the stale mask when the old source has content.
    if (node->mask == nullptr) {
      _result.binding.clearInvertedMask(node);
    }
    layer->setVisible(node->visible);
    layer->setAlpha(node->alpha);
    if (node->blendMode != BlendMode::Normal) {
      layer->setBlendMode(ToTGFX(node->blendMode));
    }

    // Apply transformation: combine x/y translation with matrix. The decomposed fields
    // (anchor/rotation/scale/skew/skewAxis, spec 6.2) only contribute when both matrix3D and
    // matrix are identity — the priority matrix3D > matrix > decomposed fields.
    auto matrix = ToTGFX(BuildLayerEffectiveMatrix(node));
    auto layerPos = node->renderPosition();
    if (layerPos.x != 0 || layerPos.y != 0) {
      matrix = tgfx::Matrix::MakeTrans(layerPos.x, layerPos.y) * matrix;
    }
    if (!matrix.isIdentity()) {
      layer->setMatrix(matrix);
    }

    // Apply 3D matrix if present (overrides 2D matrix)
    if (!node->matrix3D.isIdentity()) {
      layer->setMatrix3D(ToTGFX3D(node->matrix3D));
    }
    if (node->preserve3D) {
      layer->setPreserve3D(true);
    }

    // Apply layer rendering attributes
    if (!node->antiAlias) {
      layer->setAllowsEdgeAntialiasing(false);
    }
    layer->setAllowsGroupOpacity(node->groupOpacity);
    if (!node->passThroughBackground) {
      layer->setPassThroughBackground(false);
    }
    if (node->hasScrollRect) {
      layer->setScrollRect(ToTGFX(node->scrollRect));
    }

    // Layer styles
    std::vector<std::shared_ptr<tgfx::LayerStyle>> styles;
    styles.reserve(node->styles.size());
    for (const auto& style : node->styles) {
      auto tgfxStyle = convertLayerStyle(style);
      if (tgfxStyle) {
        if (style->excludeChildEffects) {
          tgfxStyle->setExcludeChildEffects(true);
        }
        styles.push_back(tgfxStyle);
      }
    }
    if (!styles.empty()) {
      layer->setLayerStyles(styles);
    }

    // Layer filters
#if !PAG_DISABLE_LAYER_FILTERS
    std::vector<std::shared_ptr<tgfx::LayerFilter>> filters;
    filters.reserve(node->filters.size());
    std::shared_ptr<MotionBlurLayerFilter> motionBlurFilter = nullptr;
    LayerRuntimeTarget* motionBlurTarget = nullptr;
    for (const auto& filter : node->filters) {
      auto tgfxFilter = convertLayerFilter(filter);
      if (tgfxFilter) {
        if (filter->nodeType() == NodeType::DisplacementMapFilter) {
          auto* mapNode = static_cast<const DisplacementMapFilter*>(filter);
          if (mapNode->displacementMapLayer != nullptr) {
            _pendingDisplacementMaps.emplace_back(
                std::static_pointer_cast<DisplacementMapLayerFilter>(tgfxFilter), node,
                mapNode->displacementMapLayer);
          }
        }
        filters.push_back(tgfxFilter);
      }
    }
    // Motion blur (spec 6.2) rides the filter chain between effects and styles, matching the
    // legacy FilterRenderer order (Effects -> motionBlur -> LayerStyles). The animation driver
    // feeds the filter the layer transform sampled at frame N-1 and N; a 3D layer skips the
    // effect entirely, as the legacy renderer does.
    if (node->motionBlur && node->matrix3D.isIdentity()) {
      motionBlurFilter = MotionBlurLayerFilter::Make();
      filters.push_back(motionBlurFilter);
      motionBlurTarget = static_cast<LayerRuntimeTarget*>(_result.binding.getTarget(node));
      if (motionBlurTarget != nullptr) {
        _result.binding.setMotionBlurTarget(node, motionBlurTarget);
      }
    } else {
      _result.binding.setMotionBlurTarget(node, nullptr);
      if (auto* target = static_cast<LayerRuntimeTarget*>(_result.binding.getTarget(node))) {
        target->clearMotionBlurFilter();
      }
    }
    // Spread drop shadows ride the filter chain like the blow-position styles below: the tgfx
    // native DropShadowStyle derives the spread from the layer's vector contour, which text and
    // group layers cannot provide (the shadow would be skipped entirely), so the legacy
    // SolidStroke core path runs instead. Spread-less shadows stay on the native binding.
#if !PAG_DISABLE_SHADOW_STYLES
    for (const auto& style : node->styles) {
      if (style == nullptr || style->nodeType() != NodeType::DropShadowStyle) {
        continue;
      }
      auto* shadowNode = static_cast<const DropShadowStyle*>(style);
      if (shadowNode->spread <= 0.0f) {
        continue;
      }
      auto shadowFilter = std::make_shared<DropShadowLayerFilter>();
      shadowFilter->setOffsetX(shadowNode->offsetX);
      shadowFilter->setOffsetY(shadowNode->offsetY);
      shadowFilter->setBlurX(shadowNode->blurX);
      shadowFilter->setBlurY(shadowNode->blurY);
      shadowFilter->setSpread(shadowNode->spread);
      shadowFilter->setColor(ToTGFX(shadowNode->color));
      shadowFilter->setBlendMode(ToTGFX(shadowNode->blendMode));
      shadowFilter->setShowBehindLayer(shadowNode->showBehindLayer);
      filters.push_back(shadowFilter);
      _result.binding.set(shadowNode, shadowFilter);
      bindDropShadowSpreadChannels(shadowNode);
    }
#endif  // !PAG_DISABLE_SHADOW_STYLES
    // Outer glow styles have no tgfx-native equivalent and ride the layer filter chain ahead
    // of the over-content styles: the legacy LayerStylesFilter draws blow-position styles
    // (outer glow) first and the source image last, so the halo composites behind every later
    // style output.
    for (const auto& style : node->styles) {
      if (style == nullptr || style->nodeType() != NodeType::OuterGlowStyle) {
        continue;
      }
      auto* glowNode = static_cast<const OuterGlowStyle*>(style);
      if (glowNode->size <= 0.0f) {
        continue;
      }
      auto glowFilter = std::make_shared<OuterGlowLayerFilter>();
      glowFilter->setColor(ToTGFX(glowNode->color));
      glowFilter->setSize(glowNode->size);
      glowFilter->setAlpha(glowNode->alpha);
      glowFilter->setSpread(glowNode->spread);
      glowFilter->setRange(glowNode->range);
      glowFilter->setBlendMode(ToTGFX(glowNode->blendMode));
      filters.push_back(glowFilter);
      _result.binding.set(glowNode, glowFilter);
      bindOuterGlowStyleChannels(glowNode);
    }
    // Stroke styles replace the content with the stroked composite (the legacy draws
    // above-position styles instead of the source image), riding the filter chain after the
    // blow-position styles and before the gradient overlay.
    for (const auto& style : node->styles) {
      if (style == nullptr || style->nodeType() != NodeType::StrokeLayerStyle) {
        continue;
      }
      auto* strokeNode = static_cast<const StrokeLayerStyle*>(style);
      if (strokeNode->size <= 0.0f) {
        continue;
      }
      auto strokeFilter = std::make_shared<StrokeLayerFilter>();
      strokeFilter->setColor(ToTGFX(strokeNode->color));
      strokeFilter->setSize(strokeNode->size);
      strokeFilter->setAlpha(strokeNode->alpha);
      strokeFilter->setPosition(strokeNode->position);
      strokeFilter->setBlendMode(ToTGFX(strokeNode->blendMode));
      filters.push_back(strokeFilter);
      _result.binding.set(strokeNode, strokeFilter);
      bindStrokeLayerStyleChannels(strokeNode);
    }
    // Gradient overlay styles have no tgfx-native equivalent and ride the layer filter chain,
    // appended after the node filters so they apply over the effect-processed content, matching
    // the legacy FilterRenderer order (styles run after effects).
    for (const auto& style : node->styles) {
      if (style == nullptr || style->nodeType() != NodeType::GradientOverlayStyle) {
        continue;
      }
      auto* overlayNode = static_cast<const GradientOverlayStyle*>(style);
      auto overlayFilter = std::make_shared<GradientOverlayLayerFilter>();
      overlayFilter->setAlpha(overlayNode->alpha);
      overlayFilter->setAngle(overlayNode->angle);
      overlayFilter->setOverlayType(overlayNode->overlayType);
      overlayFilter->setReverse(overlayNode->reverse);
      overlayFilter->setScale(overlayNode->scale);
      overlayFilter->setOffsetX(overlayNode->offsetX);
      overlayFilter->setOffsetY(overlayNode->offsetY);
      overlayFilter->setBlendMode(ToTGFX(overlayNode->blendMode));
      if (overlayNode->gradient != nullptr) {
        std::vector<tgfx::Color> colors = {};
        std::vector<float> positions = {};
        colors.reserve(overlayNode->gradient->colorStops.size());
        positions.reserve(overlayNode->gradient->colorStops.size());
        for (const auto& stop : overlayNode->gradient->colorStops) {
          if (stop != nullptr) {
            colors.push_back(ToTGFX(stop->color));
            positions.push_back(stop->offset);
          }
        }
        overlayFilter->setGradientStops(std::move(colors), std::move(positions));
      }
      filters.push_back(overlayFilter);
      _result.binding.set(overlayNode, overlayFilter);
      bindGradientOverlayStyleChannels(overlayNode);
    }
    if (!filters.empty()) {
      layer->setFilterScale(LegacyFilterScaleFactor(node),
                            IsRasterImageLayer(node) ? 1.0f : 0.0f);
      if (motionBlurFilter != nullptr && motionBlurTarget != nullptr) {
        // Start on the direct draw path: a filter, even one whose shader samples a zero velocity,
        // forces an offscreen pass that changes edge coverage and color rounding. The target swaps
        // the filter in only when a frame actually moves the layer.
        auto inactiveFilters = filters;
        inactiveFilters.erase(
            std::remove(inactiveFilters.begin(), inactiveFilters.end(), motionBlurFilter),
            inactiveFilters.end());
        motionBlurTarget->setMotionBlurFilter(motionBlurFilter, filters, inactiveFilters);
        layer->setFilters(std::move(inactiveFilters));
      } else {
        layer->setFilters(filters);
      }
    }
#endif  // !PAG_DISABLE_LAYER_FILTERS
  }

  std::shared_ptr<tgfx::LayerStyle> convertLayerStyle(const LayerStyle* node) {
    if (!node) {
      return nullptr;
    }

    switch (node->nodeType()) {
      case NodeType::DropShadowStyle: {
#if PAG_DISABLE_SHADOW_STYLES
        return nullptr;
#else
        auto style = static_cast<const DropShadowStyle*>(node);
        if (style->spread > 0.0f) {
          // Spread shadows ride the layer filter chain instead (see the filters section).
          return nullptr;
        }
        auto tgfxStyle =
            tgfx::DropShadowStyle::Make(style->offsetX, style->offsetY, style->blurX, style->blurY,
                                        ToTGFX(style->color), style->showBehindLayer);
        if (node->blendMode != BlendMode::Normal) {
          tgfxStyle->setBlendMode(ToTGFX(node->blendMode));
        }
        _result.binding.set(style, tgfxStyle);
        bindDropShadowStyleChannels(style);
        return tgfxStyle;
#endif
      }
      case NodeType::InnerShadowStyle: {
#if PAG_DISABLE_SHADOW_STYLES
        return nullptr;
#else
        auto style = static_cast<const InnerShadowStyle*>(node);
        auto tgfxStyle = tgfx::InnerShadowStyle::Make(style->offsetX, style->offsetY, style->blurX,
                                                      style->blurY, ToTGFX(style->color));
        if (node->blendMode != BlendMode::Normal) {
          tgfxStyle->setBlendMode(ToTGFX(node->blendMode));
        }
        _result.binding.set(style, tgfxStyle);
        bindInnerShadowStyleChannels(style);
        return tgfxStyle;
#endif
      }
      case NodeType::BackgroundBlurStyle: {
#if PAG_DISABLE_BACKGROUND_BLUR_STYLE
        return nullptr;
#else
        auto style = static_cast<const pagx::BackgroundBlurStyle*>(node);
        auto tgfxStyle =
            tgfx::BackgroundBlurStyle::Make(style->blurX, style->blurY, ToTGFX(style->tileMode));
        if (node->blendMode != BlendMode::Normal) {
          tgfxStyle->setBlendMode(ToTGFX(node->blendMode));
        }
        _result.binding.set(style, tgfxStyle);
        bindBackgroundBlurStyleChannels(style);
        return tgfxStyle;
#endif
      }
      case NodeType::GlassStyle: {
#if PAG_DISABLE_GLASS_STYLE
        return nullptr;
#else
        auto style = static_cast<const pagx::GlassStyle*>(node);
        auto tgfxStyle =
            tgfx::GlassStyle::Make(style->refraction, style->depth, style->frost, style->dispersion,
                                   style->splay, style->lightAngle, style->lightIntensity);
        if (node->blendMode != BlendMode::Normal) {
          tgfxStyle->setBlendMode(ToTGFX(node->blendMode));
        }
        _result.binding.set(style, tgfxStyle);
        bindGlassStyleChannels(style);
        return tgfxStyle;
#endif
      }
      case NodeType::NoiseStyle: {
        auto style = static_cast<const pagx::NoiseStyle*>(node);
        if (style->size <= 0.0f) {
          return nullptr;
        }
        std::shared_ptr<tgfx::NoiseStyle> tgfxStyle;
        switch (style->mode) {
          case NoiseMode::Mono:
            tgfxStyle = tgfx::NoiseStyle::MakeMono(style->size, style->density,
                                                   ToTGFX(style->color), style->seed);
            break;
          case NoiseMode::Duo:
            tgfxStyle =
                tgfx::NoiseStyle::MakeDuo(style->size, style->density, ToTGFX(style->firstColor),
                                          ToTGFX(style->secondColor), style->seed);
            break;
          case NoiseMode::Multi:
            tgfxStyle = tgfx::NoiseStyle::MakeMulti(style->size, style->density, style->opacity,
                                                    style->seed);
            break;
        }
        if (tgfxStyle && node->blendMode != BlendMode::Normal) {
          tgfxStyle->setBlendMode(ToTGFX(node->blendMode));
        }
        _result.binding.set(style, tgfxStyle);
        bindNoiseStyleChannels(style);
        return tgfxStyle;
      }
      default:
        return nullptr;
    }
  }

  static void WriteDropShadowStyleOffsetX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DropShadowStyle*>(object);
    style->setOffsetX(MixFloat(style->offsetX(), *v, mix));
  }

  static void WriteDropShadowStyleOffsetY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DropShadowStyle*>(object);
    style->setOffsetY(MixFloat(style->offsetY(), *v, mix));
  }

  static void WriteDropShadowStyleBlurX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DropShadowStyle*>(object);
    style->setBlurrinessX(MixFloat(style->blurrinessX(), *v, mix));
  }

  static void WriteDropShadowStyleBlurY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DropShadowStyle*>(object);
    style->setBlurrinessY(MixFloat(style->blurrinessY(), *v, mix));
  }

  static void WriteDropShadowStyleColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DropShadowStyle*>(object);
    auto target = ToTGFX(*v);
    style->setColor(MixTGFXColor(style->color(), target, mix));
  }

  static void WriteDropShadowStyleShowBehindLayer(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<tgfx::DropShadowStyle*>(object)->setShowBehindLayer(*v);
  }

  static void WriteGradientOverlayStyleAlpha(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GradientOverlayLayerFilter*>(object);
    filter->setAlpha(MixFloat(filter->alpha(), *v, mix));
  }

  static void WriteGradientOverlayStyleAngle(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GradientOverlayLayerFilter*>(object);
    filter->setAngle(MixFloat(filter->angle(), *v, mix));
  }

  static void WriteGradientOverlayStyleScale(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GradientOverlayLayerFilter*>(object);
    filter->setScale(MixFloat(filter->scale(), *v, mix));
  }

  static void WriteGradientOverlayStyleOffsetX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GradientOverlayLayerFilter*>(object);
    filter->setOffsetX(MixFloat(filter->offsetX(), *v, mix));
  }

  static void WriteGradientOverlayStyleOffsetY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GradientOverlayLayerFilter*>(object);
    filter->setOffsetY(MixFloat(filter->offsetY(), *v, mix));
  }

  static void WriteGradientOverlayStyleReverse(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<GradientOverlayLayerFilter*>(object)->setReverse(*v);
  }

  static void WriteOuterGlowStyleColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<OuterGlowLayerFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  static void WriteOuterGlowStyleAlpha(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<OuterGlowLayerFilter*>(object);
    filter->setAlpha(MixFloat(filter->alpha(), *v, mix));
  }

  static void WriteOuterGlowStyleSize(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<OuterGlowLayerFilter*>(object);
    filter->setSize(MixFloat(filter->size(), *v, mix));
  }

  static void WriteOuterGlowStyleSpread(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<OuterGlowLayerFilter*>(object);
    filter->setSpread(MixFloat(filter->spread(), *v, mix));
  }

  static void WriteOuterGlowStyleRange(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<OuterGlowLayerFilter*>(object);
    filter->setRange(MixFloat(filter->range(), *v, mix));
  }

  static void WriteStrokeLayerStyleColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<StrokeLayerFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  static void WriteStrokeLayerStyleAlpha(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<StrokeLayerFilter*>(object);
    filter->setAlpha(MixFloat(filter->alpha(), *v, mix));
  }

  static void WriteStrokeLayerStyleSize(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<StrokeLayerFilter*>(object);
    filter->setSize(MixFloat(filter->size(), *v, mix));
  }

  static void WriteStrokeLayerStylePosition(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<int>(&value);
    if (v == nullptr) {
      return;
    }
    auto position = static_cast<StrokePosition>(*v);
    if (position != StrokePosition::Outside && position != StrokePosition::Center &&
        position != StrokePosition::Inside) {
      return;
    }
    static_cast<StrokeLayerFilter*>(object)->setPosition(position);
  }

  void bindStrokeLayerStyleChannels(const StrokeLayerStyle* node) {
    _result.binding.setAccessor(node, "color", WriteStrokeLayerStyleColor,
                                ReadColorChannel<StrokeLayerFilter, &StrokeLayerFilter::color>);
    _result.binding.setAccessor(node, "alpha", WriteStrokeLayerStyleAlpha,
                                ReadScalar<StrokeLayerFilter, &StrokeLayerFilter::alpha>);
    _result.binding.setAccessor(node, "size", WriteStrokeLayerStyleSize,
                                ReadScalar<StrokeLayerFilter, &StrokeLayerFilter::size>);
    _result.binding.setAccessor(node, "position", WriteStrokeLayerStylePosition,
                                ReadInteger<StrokeLayerFilter, &StrokeLayerFilter::position>);
  }

  static void WriteDropShadowSpreadOffsetX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DropShadowLayerFilter*>(object);
    filter->setOffsetX(MixFloat(filter->offsetX(), *v, mix));
  }

  static void WriteDropShadowSpreadOffsetY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DropShadowLayerFilter*>(object);
    filter->setOffsetY(MixFloat(filter->offsetY(), *v, mix));
  }

  static void WriteDropShadowSpreadBlurX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DropShadowLayerFilter*>(object);
    filter->setBlurX(MixFloat(filter->blurX(), *v, mix));
  }

  static void WriteDropShadowSpreadBlurY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DropShadowLayerFilter*>(object);
    filter->setBlurY(MixFloat(filter->blurY(), *v, mix));
  }

  static void WriteDropShadowSpreadSpread(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DropShadowLayerFilter*>(object);
    filter->setSpread(MixFloat(filter->spread(), *v, mix));
  }

  static void WriteDropShadowSpreadColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DropShadowLayerFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  static void WriteDropShadowSpreadShowBehindLayer(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DropShadowLayerFilter*>(object)->setShowBehindLayer(*v);
  }

  void bindDropShadowSpreadChannels(const DropShadowStyle* node) {
    _result.binding.setAccessor(node, "offsetX", WriteDropShadowSpreadOffsetX,
                                ReadScalar<DropShadowLayerFilter, &DropShadowLayerFilter::offsetX>);
    _result.binding.setAccessor(node, "offsetY", WriteDropShadowSpreadOffsetY,
                                ReadScalar<DropShadowLayerFilter, &DropShadowLayerFilter::offsetY>);
    _result.binding.setAccessor(node, "blurX", WriteDropShadowSpreadBlurX,
                                ReadScalar<DropShadowLayerFilter, &DropShadowLayerFilter::blurX>);
    _result.binding.setAccessor(node, "blurY", WriteDropShadowSpreadBlurY,
                                ReadScalar<DropShadowLayerFilter, &DropShadowLayerFilter::blurY>);
    _result.binding.setAccessor(node, "spread", WriteDropShadowSpreadSpread,
                                ReadScalar<DropShadowLayerFilter, &DropShadowLayerFilter::spread>);
    _result.binding.setAccessor(
        node, "color", WriteDropShadowSpreadColor,
        ReadColorChannel<DropShadowLayerFilter, &DropShadowLayerFilter::color>);
    _result.binding.setAccessor(
        node, "showBehindLayer", WriteDropShadowSpreadShowBehindLayer,
        ReadBoolean<DropShadowLayerFilter, &DropShadowLayerFilter::showBehindLayer>);
  }

  void bindOuterGlowStyleChannels(const OuterGlowStyle* node) {
    _result.binding.setAccessor(
        node, "color", WriteOuterGlowStyleColor,
        ReadColorChannel<OuterGlowLayerFilter, &OuterGlowLayerFilter::color>);
    _result.binding.setAccessor(node, "alpha", WriteOuterGlowStyleAlpha,
                                ReadScalar<OuterGlowLayerFilter, &OuterGlowLayerFilter::alpha>);
    _result.binding.setAccessor(node, "size", WriteOuterGlowStyleSize,
                                ReadScalar<OuterGlowLayerFilter, &OuterGlowLayerFilter::size>);
    _result.binding.setAccessor(node, "spread", WriteOuterGlowStyleSpread,
                                ReadScalar<OuterGlowLayerFilter, &OuterGlowLayerFilter::spread>);
    _result.binding.setAccessor(node, "range", WriteOuterGlowStyleRange,
                                ReadScalar<OuterGlowLayerFilter, &OuterGlowLayerFilter::range>);
  }

  void bindGradientOverlayStyleChannels(const GradientOverlayStyle* node) {
    _result.binding.setAccessor(
        node, "alpha", WriteGradientOverlayStyleAlpha,
        ReadScalar<GradientOverlayLayerFilter, &GradientOverlayLayerFilter::alpha>);
    _result.binding.setAccessor(
        node, "angle", WriteGradientOverlayStyleAngle,
        ReadScalar<GradientOverlayLayerFilter, &GradientOverlayLayerFilter::angle>);
    _result.binding.setAccessor(
        node, "scale", WriteGradientOverlayStyleScale,
        ReadScalar<GradientOverlayLayerFilter, &GradientOverlayLayerFilter::scale>);
    _result.binding.setAccessor(
        node, "offsetX", WriteGradientOverlayStyleOffsetX,
        ReadScalar<GradientOverlayLayerFilter, &GradientOverlayLayerFilter::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY", WriteGradientOverlayStyleOffsetY,
        ReadScalar<GradientOverlayLayerFilter, &GradientOverlayLayerFilter::offsetY>);
    _result.binding.setAccessor(
        node, "reverse", WriteGradientOverlayStyleReverse,
        ReadBoolean<GradientOverlayLayerFilter, &GradientOverlayLayerFilter::reverse>);
  }

  void bindDropShadowStyleChannels(const DropShadowStyle* node) {
    _result.binding.setAccessor(node, "offsetX", WriteDropShadowStyleOffsetX,
                                ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::offsetX>);
    _result.binding.setAccessor(node, "offsetY", WriteDropShadowStyleOffsetY,
                                ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::offsetY>);
    _result.binding.setAccessor(
        node, "blurX", WriteDropShadowStyleBlurX,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY", WriteDropShadowStyleBlurY,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::blurrinessY>);
    _result.binding.setAccessor(
        node, "color", WriteDropShadowStyleColor,
        ReadColorChannel<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::color>);
    _result.binding.setAccessor(
        node, "showBehindLayer", WriteDropShadowStyleShowBehindLayer,
        ReadBoolean<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::showBehindLayer>);
  }

  static void WriteInnerShadowStyleOffsetX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::InnerShadowStyle*>(object);
    style->setOffsetX(MixFloat(style->offsetX(), *v, mix));
  }

  static void WriteInnerShadowStyleOffsetY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::InnerShadowStyle*>(object);
    style->setOffsetY(MixFloat(style->offsetY(), *v, mix));
  }

  static void WriteInnerShadowStyleBlurX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::InnerShadowStyle*>(object);
    style->setBlurrinessX(MixFloat(style->blurrinessX(), *v, mix));
  }

  static void WriteInnerShadowStyleBlurY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::InnerShadowStyle*>(object);
    style->setBlurrinessY(MixFloat(style->blurrinessY(), *v, mix));
  }

  static void WriteInnerShadowStyleColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::InnerShadowStyle*>(object);
    auto target = ToTGFX(*v);
    style->setColor(MixTGFXColor(style->color(), target, mix));
  }

  void bindInnerShadowStyleChannels(const InnerShadowStyle* node) {
    _result.binding.setAccessor(
        node, "offsetX", WriteInnerShadowStyleOffsetX,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY", WriteInnerShadowStyleOffsetY,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::offsetY>);
    _result.binding.setAccessor(
        node, "blurX", WriteInnerShadowStyleBlurX,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY", WriteInnerShadowStyleBlurY,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::blurrinessY>);
    _result.binding.setAccessor(
        node, "color", WriteInnerShadowStyleColor,
        ReadColorChannel<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::color>);
  }

  static void WriteBackgroundBlurStyleBlurX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::BackgroundBlurStyle*>(object);
    style->setBlurrinessX(MixFloat(style->blurrinessX(), *v, mix));
  }

  static void WriteBackgroundBlurStyleBlurY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::BackgroundBlurStyle*>(object);
    style->setBlurrinessY(MixFloat(style->blurrinessY(), *v, mix));
  }

  void bindBackgroundBlurStyleChannels(const BackgroundBlurStyle* node) {
    _result.binding.setAccessor(
        node, "blurX", WriteBackgroundBlurStyleBlurX,
        ReadScalar<tgfx::BackgroundBlurStyle, &tgfx::BackgroundBlurStyle::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY", WriteBackgroundBlurStyleBlurY,
        ReadScalar<tgfx::BackgroundBlurStyle, &tgfx::BackgroundBlurStyle::blurrinessY>);
  }

  void bindGlassStyleChannels(const pagx::GlassStyle* node) {
    _result.binding.setAccessor(node, "refraction",
                                WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::refraction,
                                                &tgfx::GlassStyle::setRefraction>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::refraction>);
    _result.binding.setAccessor(
        node, "depth",
        WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::depth, &tgfx::GlassStyle::setDepth>,
        ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::depth>);
    _result.binding.setAccessor(
        node, "frost",
        WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::frost, &tgfx::GlassStyle::setFrost>,
        ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::frost>);
    _result.binding.setAccessor(node, "dispersion",
                                WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::dispersion,
                                                &tgfx::GlassStyle::setDispersion>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::dispersion>);
    _result.binding.setAccessor(
        node, "splay",
        WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::splay, &tgfx::GlassStyle::setSplay>,
        ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::splay>);
    _result.binding.setAccessor(node, "lightAngle",
                                WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::lightAngle,
                                                &tgfx::GlassStyle::setLightAngle>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::lightAngle>);
    _result.binding.setAccessor(node, "lightIntensity",
                                WriteMixedFloat<tgfx::GlassStyle, &tgfx::GlassStyle::lightIntensity,
                                                &tgfx::GlassStyle::setLightIntensity>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::lightIntensity>);
  }

  static void WriteNoiseStyleSize(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::NoiseStyle*>(object);
    style->setSize(MixFloat(style->size(), *v, mix));
  }

  static void WriteNoiseStyleDensity(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::NoiseStyle*>(object);
    style->setDensity(MixFloat(style->density(), *v, mix));
  }

  static void WriteNoiseStyleSeed(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::NoiseStyle*>(object);
    style->setSeed(MixFloat(style->seed(), *v, mix));
  }

  static void WriteNoiseStyleColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::MonoNoiseStyle*>(object);
    auto target = ToTGFX(*v);
    style->setColor(MixTGFXColor(style->color(), target, mix));
  }

  static void WriteNoiseStyleFirstColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DuoNoiseStyle*>(object);
    auto target = ToTGFX(*v);
    style->setFirstColor(MixTGFXColor(style->firstColor(), target, mix));
  }

  static void WriteNoiseStyleSecondColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::DuoNoiseStyle*>(object);
    auto target = ToTGFX(*v);
    style->setSecondColor(MixTGFXColor(style->secondColor(), target, mix));
  }

  static void WriteNoiseStyleOpacity(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* style = static_cast<tgfx::MultiNoiseStyle*>(object);
    style->setOpacity(MixFloat(style->opacity(), *v, mix));
  }

  void bindNoiseStyleChannels(const pagx::NoiseStyle* node) {
    _result.binding.setAccessor(node, "size", WriteNoiseStyleSize,
                                ReadScalar<tgfx::NoiseStyle, &tgfx::NoiseStyle::size>);
    _result.binding.setAccessor(node, "density", WriteNoiseStyleDensity,
                                ReadScalar<tgfx::NoiseStyle, &tgfx::NoiseStyle::density>);
    _result.binding.setAccessor(node, "seed", WriteNoiseStyleSeed,
                                ReadScalar<tgfx::NoiseStyle, &tgfx::NoiseStyle::seed>);
    switch (node->mode) {
      case NoiseMode::Mono:
        _result.binding.setAccessor(
            node, "color", WriteNoiseStyleColor,
            ReadColorChannel<tgfx::MonoNoiseStyle, &tgfx::MonoNoiseStyle::color>);
        break;
      case NoiseMode::Duo:
        _result.binding.setAccessor(
            node, "firstColor", WriteNoiseStyleFirstColor,
            ReadColorChannel<tgfx::DuoNoiseStyle, &tgfx::DuoNoiseStyle::firstColor>);
        _result.binding.setAccessor(
            node, "secondColor", WriteNoiseStyleSecondColor,
            ReadColorChannel<tgfx::DuoNoiseStyle, &tgfx::DuoNoiseStyle::secondColor>);
        break;
      case NoiseMode::Multi:
        _result.binding.setAccessor(
            node, "opacity", WriteNoiseStyleOpacity,
            ReadScalar<tgfx::MultiNoiseStyle, &tgfx::MultiNoiseStyle::opacity>);
        break;
    }
  }

  static void WriteBlurFilterX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::BlurFilter*>(object);
    filter->setBlurrinessX(MixFloat(filter->blurrinessX(), *v, mix));
  }

  static void WriteBlurFilterY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::BlurFilter*>(object);
    filter->setBlurrinessY(MixFloat(filter->blurrinessY(), *v, mix));
  }

  void bindBlurFilterChannels(const BlurFilter* node) {
    _result.binding.setAccessor(node, "blurX", WriteBlurFilterX,
                                ReadScalar<tgfx::BlurFilter, &tgfx::BlurFilter::blurrinessX>);
    _result.binding.setAccessor(node, "blurY", WriteBlurFilterY,
                                ReadScalar<tgfx::BlurFilter, &tgfx::BlurFilter::blurrinessY>);
  }

  static void WriteLevelsIndividualInputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setInputBlack(MixFloat(filter->inputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualInputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setInputWhite(MixFloat(filter->inputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualGamma(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setGamma(MixFloat(filter->gamma(), *v, mix));
  }

  static void WriteLevelsIndividualOutputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setOutputBlack(MixFloat(filter->outputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualOutputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setOutputWhite(MixFloat(filter->outputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualRedInputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setRedInputBlack(MixFloat(filter->redInputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualRedInputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setRedInputWhite(MixFloat(filter->redInputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualRedGamma(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setRedGamma(MixFloat(filter->redGamma(), *v, mix));
  }

  static void WriteLevelsIndividualRedOutputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setRedOutputBlack(MixFloat(filter->redOutputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualRedOutputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setRedOutputWhite(MixFloat(filter->redOutputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualGreenInputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setGreenInputBlack(MixFloat(filter->greenInputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualGreenInputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setGreenInputWhite(MixFloat(filter->greenInputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualGreenGamma(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setGreenGamma(MixFloat(filter->greenGamma(), *v, mix));
  }

  static void WriteLevelsIndividualGreenOutputBlack(void* object, const KeyValue& value,
                                                    float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setGreenOutputBlack(MixFloat(filter->greenOutputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualGreenOutputWhite(void* object, const KeyValue& value,
                                                    float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setGreenOutputWhite(MixFloat(filter->greenOutputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualBlueInputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setBlueInputBlack(MixFloat(filter->blueInputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualBlueInputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setBlueInputWhite(MixFloat(filter->blueInputWhite(), *v, mix));
  }

  static void WriteLevelsIndividualBlueGamma(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setBlueGamma(MixFloat(filter->blueGamma(), *v, mix));
  }

  static void WriteLevelsIndividualBlueOutputBlack(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setBlueOutputBlack(MixFloat(filter->blueOutputBlack(), *v, mix));
  }

  static void WriteLevelsIndividualBlueOutputWhite(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<LevelsIndividualLayerFilter*>(object);
    filter->setBlueOutputWhite(MixFloat(filter->blueOutputWhite(), *v, mix));
  }

  static void WriteMotionTileFilterCenterX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setTileCenter(MixFloat(filter->tileCenterX(), *v, mix), filter->tileCenterY());
  }

  static void WriteMotionTileFilterCenterY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setTileCenter(filter->tileCenterX(), MixFloat(filter->tileCenterY(), *v, mix));
  }

  static void WriteMotionTileFilterTileWidth(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setTileWidth(MixFloat(filter->tileWidth(), *v, mix));
  }

  static void WriteMotionTileFilterTileHeight(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setTileHeight(MixFloat(filter->tileHeight(), *v, mix));
  }

  static void WriteMotionTileFilterOutputWidth(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setOutputWidth(MixFloat(filter->outputWidth(), *v, mix));
  }

  static void WriteMotionTileFilterOutputHeight(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setOutputHeight(MixFloat(filter->outputHeight(), *v, mix));
  }

  static void WriteMotionTileFilterMirrorEdges(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<MotionTileLayerFilter*>(object)->setMirrorEdges(*v);
  }

  static void WriteMotionTileFilterHorizontalPhaseShift(void* object, const KeyValue& value,
                                                        float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<MotionTileLayerFilter*>(object)->setHorizontalPhaseShift(*v);
  }

  static void WriteMotionTileFilterPhase(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MotionTileLayerFilter*>(object);
    filter->setPhase(MixFloat(filter->phase(), *v, mix));
  }

  static void WriteBulgeFilterHorizontalRadius(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BulgeLayerFilter*>(object);
    filter->setHorizontalRadius(MixFloat(filter->horizontalRadius(), *v, mix));
  }

  static void WriteBulgeFilterVerticalRadius(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BulgeLayerFilter*>(object);
    filter->setVerticalRadius(MixFloat(filter->verticalRadius(), *v, mix));
  }

  static void WriteBulgeFilterCenterX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BulgeLayerFilter*>(object);
    filter->setBulgeCenter(MixFloat(filter->bulgeCenterX(), *v, mix), filter->bulgeCenterY());
  }

  static void WriteBulgeFilterCenterY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BulgeLayerFilter*>(object);
    filter->setBulgeCenter(filter->bulgeCenterX(), MixFloat(filter->bulgeCenterY(), *v, mix));
  }

  static void WriteBulgeFilterHeight(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BulgeLayerFilter*>(object);
    filter->setBulgeHeight(MixFloat(filter->bulgeHeight(), *v, mix));
  }

  static void WriteBulgeFilterPinning(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<BulgeLayerFilter*>(object)->setPinning(*v);
  }

  static void WriteCornerPinFilterCorner(void* object, const KeyValue& value, float mix, int index,
                                         bool isX) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<CornerPinLayerFilter*>(object);
    auto x = filter->upperLeftX();
    auto y = filter->upperLeftY();
    if (index == 1) {
      x = filter->upperRightX();
      y = filter->upperRightY();
    } else if (index == 2) {
      x = filter->lowerLeftX();
      y = filter->lowerLeftY();
    } else if (index == 3) {
      x = filter->lowerRightX();
      y = filter->lowerRightY();
    }
    if (isX) {
      x = MixFloat(x, *v, mix);
    } else {
      y = MixFloat(y, *v, mix);
    }
    filter->setCorner(index, x, y);
  }

  static void WriteCornerPinFilterUpperLeftX(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 0, true);
  }

  static void WriteCornerPinFilterUpperLeftY(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 0, false);
  }

  static void WriteCornerPinFilterUpperRightX(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 1, true);
  }

  static void WriteCornerPinFilterUpperRightY(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 1, false);
  }

  static void WriteCornerPinFilterLowerLeftX(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 2, true);
  }

  static void WriteCornerPinFilterLowerLeftY(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 2, false);
  }

  static void WriteCornerPinFilterLowerRightX(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 3, true);
  }

  static void WriteCornerPinFilterLowerRightY(void* object, const KeyValue& value, float mix) {
    WriteCornerPinFilterCorner(object, value, mix, 3, false);
  }

  static void WriteDisplacementMapFilterMaxHorizontal(void* object, const KeyValue& value,
                                                      float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DisplacementMapLayerFilter*>(object);
    filter->setMaxHorizontalDisplacement(MixFloat(filter->maxHorizontalDisplacement(), *v, mix));
  }

  static void WriteDisplacementMapFilterMaxVertical(void* object, const KeyValue& value,
                                                    float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DisplacementMapLayerFilter*>(object);
    filter->setMaxVerticalDisplacement(MixFloat(filter->maxVerticalDisplacement(), *v, mix));
  }

  static void WriteDisplacementMapFilterEdgeBehavior(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DisplacementMapLayerFilter*>(object)->setEdgeBehavior(*v);
  }

  static void WriteDisplacementMapFilterExpandOutput(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DisplacementMapLayerFilter*>(object)->setExpandOutput(*v);
  }

  static void WriteDisplacementMapFilterBehavior(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<int>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DisplacementMapLayerFilter*>(object)->setDisplacementMapBehavior(
        static_cast<DisplacementMapBehavior>(*v));
  }

  static void WriteDisplacementMapFilterUseForHorizontal(void* object, const KeyValue& value,
                                                         float) {
    auto* v = std::get_if<int>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DisplacementMapLayerFilter*>(object)->setUseForHorizontalDisplacement(
        static_cast<DisplacementMapSource>(*v));
  }

  static void WriteDisplacementMapFilterUseForVertical(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<int>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DisplacementMapLayerFilter*>(object)->setUseForVerticalDisplacement(
        static_cast<DisplacementMapSource>(*v));
  }

  static void WriteDisplacementMapFilterEffectOpacity(void* object, const KeyValue& value,
                                                      float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<DisplacementMapLayerFilter*>(object);
    filter->setEffectOpacity(MixFloat(filter->effectOpacity(), *v, mix));
  }

  static void WriteDisplacementMapFilterEnabled(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<DisplacementMapLayerFilter*>(object)->setEnabled(*v);
  }

  static void WriteBrightnessContrastFilterBrightness(void* object, const KeyValue& value,
                                                      float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BrightnessContrastLayerFilter*>(object);
    filter->setBrightness(MixFloat(filter->brightness(), *v, mix));
  }

  static void WriteBrightnessContrastFilterContrast(void* object, const KeyValue& value,
                                                    float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<BrightnessContrastLayerFilter*>(object);
    filter->setContrast(MixFloat(filter->contrast(), *v, mix));
  }

  static void WriteHueSaturationFilterValue(void* object, const KeyValue& value, float mix,
                                            int field) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<HueSaturationLayerFilter*>(object);
    switch (field) {
      case 0:
        filter->setHue(MixFloat(filter->hue(), *v, mix));
        break;
      case 1:
        filter->setSaturation(MixFloat(filter->saturation(), *v, mix));
        break;
      case 2:
        filter->setLightness(MixFloat(filter->lightness(), *v, mix));
        break;
      case 4:
        filter->setColorizeHue(MixFloat(filter->colorizeHue(), *v, mix));
        break;
      case 5:
        filter->setColorizeSaturation(MixFloat(filter->colorizeSaturation(), *v, mix));
        break;
      case 6:
        filter->setColorizeLightness(MixFloat(filter->colorizeLightness(), *v, mix));
        break;
    }
  }

  static void WriteHueSaturationFilterHue(void* object, const KeyValue& value, float mix) {
    WriteHueSaturationFilterValue(object, value, mix, 0);
  }

  static void WriteHueSaturationFilterSaturation(void* object, const KeyValue& value, float mix) {
    WriteHueSaturationFilterValue(object, value, mix, 1);
  }

  static void WriteHueSaturationFilterLightness(void* object, const KeyValue& value, float mix) {
    WriteHueSaturationFilterValue(object, value, mix, 2);
  }

  static void WriteHueSaturationFilterColorize(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<HueSaturationLayerFilter*>(object)->setColorize(*v);
  }

  static void WriteHueSaturationFilterColorizeHue(void* object, const KeyValue& value, float mix) {
    WriteHueSaturationFilterValue(object, value, mix, 4);
  }

  static void WriteHueSaturationFilterColorizeSaturation(void* object, const KeyValue& value,
                                                         float mix) {
    WriteHueSaturationFilterValue(object, value, mix, 5);
  }

  static void WriteHueSaturationFilterColorizeLightness(void* object, const KeyValue& value,
                                                        float mix) {
    WriteHueSaturationFilterValue(object, value, mix, 6);
  }

  static void WriteGlowFilterThreshold(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GlowLayerFilter*>(object);
    filter->setGlowThreshold(MixFloat(filter->glowThreshold(), *v, mix));
  }

  static void WriteGlowFilterRadius(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GlowLayerFilter*>(object);
    filter->setGlowRadius(MixFloat(filter->glowRadius(), *v, mix));
  }

  static void WriteGlowFilterIntensity(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<GlowLayerFilter*>(object);
    filter->setGlowIntensity(MixFloat(filter->glowIntensity(), *v, mix));
  }

  void bindDisplacementMapFilterChannels(const DisplacementMapFilter* node) {
    _result.binding.setAccessor(node, "maxHorizontalDisplacement",
                                WriteDisplacementMapFilterMaxHorizontal,
                                ReadScalar<DisplacementMapLayerFilter,
                                           &DisplacementMapLayerFilter::maxHorizontalDisplacement>);
    _result.binding.setAccessor(node, "maxVerticalDisplacement",
                                WriteDisplacementMapFilterMaxVertical,
                                ReadScalar<DisplacementMapLayerFilter,
                                           &DisplacementMapLayerFilter::maxVerticalDisplacement>);
    _result.binding.setAccessor(
        node, "edgeBehavior", WriteDisplacementMapFilterEdgeBehavior,
        ReadBoolean<DisplacementMapLayerFilter, &DisplacementMapLayerFilter::edgeBehavior>);
    _result.binding.setAccessor(
        node, "expandOutput", WriteDisplacementMapFilterExpandOutput,
        ReadBoolean<DisplacementMapLayerFilter, &DisplacementMapLayerFilter::expandOutput>);
    _result.binding.setAccessor(node, "displacementMapBehavior", WriteDisplacementMapFilterBehavior,
                                ReadInteger<DisplacementMapLayerFilter,
                                            &DisplacementMapLayerFilter::displacementMapBehavior>);
    _result.binding.setAccessor(
        node, "useForHorizontalDisplacement", WriteDisplacementMapFilterUseForHorizontal,
        ReadInteger<DisplacementMapLayerFilter,
                    &DisplacementMapLayerFilter::useForHorizontalDisplacement>);
    _result.binding.setAccessor(
        node, "useForVerticalDisplacement", WriteDisplacementMapFilterUseForVertical,
        ReadInteger<DisplacementMapLayerFilter,
                    &DisplacementMapLayerFilter::useForVerticalDisplacement>);
    _result.binding.setAccessor(
        node, "effectOpacity", WriteDisplacementMapFilterEffectOpacity,
        ReadScalar<DisplacementMapLayerFilter, &DisplacementMapLayerFilter::effectOpacity>);
    _result.binding.setAccessor(
        node, "enabled", WriteDisplacementMapFilterEnabled,
        ReadBoolean<DisplacementMapLayerFilter, &DisplacementMapLayerFilter::enabled>);
  }

  void bindBrightnessContrastFilterChannels(const BrightnessContrastFilter* node) {
    _result.binding.setAccessor(
        node, "brightness", WriteBrightnessContrastFilterBrightness,
        ReadScalar<BrightnessContrastLayerFilter, &BrightnessContrastLayerFilter::brightness>);
    _result.binding.setAccessor(
        node, "contrast", WriteBrightnessContrastFilterContrast,
        ReadScalar<BrightnessContrastLayerFilter, &BrightnessContrastLayerFilter::contrast>);
  }

  void bindHueSaturationFilterChannels(const HueSaturationFilter* node) {
    _result.binding.setAccessor(
        node, "hue", WriteHueSaturationFilterHue,
        ReadScalar<HueSaturationLayerFilter, &HueSaturationLayerFilter::hue>);
    _result.binding.setAccessor(
        node, "saturation", WriteHueSaturationFilterSaturation,
        ReadScalar<HueSaturationLayerFilter, &HueSaturationLayerFilter::saturation>);
    _result.binding.setAccessor(
        node, "lightness", WriteHueSaturationFilterLightness,
        ReadScalar<HueSaturationLayerFilter, &HueSaturationLayerFilter::lightness>);
    _result.binding.setAccessor(
        node, "colorize", WriteHueSaturationFilterColorize,
        ReadBoolean<HueSaturationLayerFilter, &HueSaturationLayerFilter::colorize>);
    _result.binding.setAccessor(
        node, "colorizeHue", WriteHueSaturationFilterColorizeHue,
        ReadScalar<HueSaturationLayerFilter, &HueSaturationLayerFilter::colorizeHue>);
    _result.binding.setAccessor(
        node, "colorizeSaturation", WriteHueSaturationFilterColorizeSaturation,
        ReadScalar<HueSaturationLayerFilter, &HueSaturationLayerFilter::colorizeSaturation>);
    _result.binding.setAccessor(
        node, "colorizeLightness", WriteHueSaturationFilterColorizeLightness,
        ReadScalar<HueSaturationLayerFilter, &HueSaturationLayerFilter::colorizeLightness>);
  }

  void bindGlowFilterChannels(const GlowFilter* node) {
    _result.binding.setAccessor(node, "glowThreshold", WriteGlowFilterThreshold,
                                ReadScalar<GlowLayerFilter, &GlowLayerFilter::glowThreshold>);
    _result.binding.setAccessor(node, "glowRadius", WriteGlowFilterRadius,
                                ReadScalar<GlowLayerFilter, &GlowLayerFilter::glowRadius>);
    _result.binding.setAccessor(node, "glowIntensity", WriteGlowFilterIntensity,
                                ReadScalar<GlowLayerFilter, &GlowLayerFilter::glowIntensity>);
  }

  static void WriteMosaicFilterHorizontalBlocks(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MosaicLayerFilter*>(object);
    filter->setHorizontalBlocks(MixFloat(filter->horizontalBlocks(), *v, mix));
  }

  static void WriteMosaicFilterVerticalBlocks(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<MosaicLayerFilter*>(object);
    filter->setVerticalBlocks(MixFloat(filter->verticalBlocks(), *v, mix));
  }

  static void WriteMosaicFilterSharpColors(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<MosaicLayerFilter*>(object)->setSharpColors(*v);
  }

  void bindMosaicFilterChannels(const MosaicFilter* node) {
    _result.binding.setAccessor(
        node, "horizontalBlocks", WriteMosaicFilterHorizontalBlocks,
        ReadScalar<MosaicLayerFilter, &MosaicLayerFilter::horizontalBlocks>);
    _result.binding.setAccessor(node, "verticalBlocks", WriteMosaicFilterVerticalBlocks,
                                ReadScalar<MosaicLayerFilter, &MosaicLayerFilter::verticalBlocks>);
    _result.binding.setAccessor(node, "sharpColors", WriteMosaicFilterSharpColors,
                                ReadBoolean<MosaicLayerFilter, &MosaicLayerFilter::sharpColors>);
  }

  static void WriteRadialBlurFilterAmount(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<RadialBlurLayerFilter*>(object);
    filter->setAmount(MixFloat(filter->amount(), *v, mix));
  }

  static void WriteRadialBlurFilterCenterX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<RadialBlurLayerFilter*>(object);
    filter->setCenter(MixFloat(filter->centerX(), *v, mix), filter->centerY());
  }

  static void WriteRadialBlurFilterCenterY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<RadialBlurLayerFilter*>(object);
    filter->setCenter(filter->centerX(), MixFloat(filter->centerY(), *v, mix));
  }

  void bindRadialBlurFilterChannels(const RadialBlurFilter* node) {
    _result.binding.setAccessor(node, "amount", WriteRadialBlurFilterAmount,
                                ReadScalar<RadialBlurLayerFilter, &RadialBlurLayerFilter::amount>);
    _result.binding.setAccessor(node, "center.x", WriteRadialBlurFilterCenterX,
                                ReadScalar<RadialBlurLayerFilter, &RadialBlurLayerFilter::centerX>);
    _result.binding.setAccessor(node, "center.y", WriteRadialBlurFilterCenterY,
                                ReadScalar<RadialBlurLayerFilter, &RadialBlurLayerFilter::centerY>);
  }

  void bindLevelsIndividualFilterChannels(const LevelsIndividualFilter* node) {
    _result.binding.setAccessor(
        node, "inputBlack", WriteLevelsIndividualInputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::inputBlack>);
    _result.binding.setAccessor(
        node, "inputWhite", WriteLevelsIndividualInputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::inputWhite>);
    _result.binding.setAccessor(
        node, "gamma", WriteLevelsIndividualGamma,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::gamma>);
    _result.binding.setAccessor(
        node, "outputBlack", WriteLevelsIndividualOutputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::outputBlack>);
    _result.binding.setAccessor(
        node, "outputWhite", WriteLevelsIndividualOutputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::outputWhite>);
    _result.binding.setAccessor(
        node, "redInputBlack", WriteLevelsIndividualRedInputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::redInputBlack>);
    _result.binding.setAccessor(
        node, "redInputWhite", WriteLevelsIndividualRedInputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::redInputWhite>);
    _result.binding.setAccessor(
        node, "redGamma", WriteLevelsIndividualRedGamma,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::redGamma>);
    _result.binding.setAccessor(
        node, "redOutputBlack", WriteLevelsIndividualRedOutputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::redOutputBlack>);
    _result.binding.setAccessor(
        node, "redOutputWhite", WriteLevelsIndividualRedOutputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::redOutputWhite>);
    _result.binding.setAccessor(
        node, "greenInputBlack", WriteLevelsIndividualGreenInputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::greenInputBlack>);
    _result.binding.setAccessor(
        node, "greenInputWhite", WriteLevelsIndividualGreenInputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::greenInputWhite>);
    _result.binding.setAccessor(
        node, "greenGamma", WriteLevelsIndividualGreenGamma,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::greenGamma>);
    _result.binding.setAccessor(
        node, "greenOutputBlack", WriteLevelsIndividualGreenOutputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::greenOutputBlack>);
    _result.binding.setAccessor(
        node, "greenOutputWhite", WriteLevelsIndividualGreenOutputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::greenOutputWhite>);
    _result.binding.setAccessor(
        node, "blueInputBlack", WriteLevelsIndividualBlueInputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::blueInputBlack>);
    _result.binding.setAccessor(
        node, "blueInputWhite", WriteLevelsIndividualBlueInputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::blueInputWhite>);
    _result.binding.setAccessor(
        node, "blueGamma", WriteLevelsIndividualBlueGamma,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::blueGamma>);
    _result.binding.setAccessor(
        node, "blueOutputBlack", WriteLevelsIndividualBlueOutputBlack,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::blueOutputBlack>);
    _result.binding.setAccessor(
        node, "blueOutputWhite", WriteLevelsIndividualBlueOutputWhite,
        ReadScalar<LevelsIndividualLayerFilter, &LevelsIndividualLayerFilter::blueOutputWhite>);
  }

  void bindMotionTileFilterChannels(const MotionTileFilter* node) {
    _result.binding.setAccessor(
        node, "tileCenter.x", WriteMotionTileFilterCenterX,
        ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::tileCenterX>);
    _result.binding.setAccessor(
        node, "tileCenter.y", WriteMotionTileFilterCenterY,
        ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::tileCenterY>);
    _result.binding.setAccessor(
        node, "tileWidth", WriteMotionTileFilterTileWidth,
        ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::tileWidth>);
    _result.binding.setAccessor(
        node, "tileHeight", WriteMotionTileFilterTileHeight,
        ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::tileHeight>);
    _result.binding.setAccessor(
        node, "outputWidth", WriteMotionTileFilterOutputWidth,
        ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::outputWidth>);
    _result.binding.setAccessor(
        node, "outputHeight", WriteMotionTileFilterOutputHeight,
        ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::outputHeight>);
    _result.binding.setAccessor(node, "phase", WriteMotionTileFilterPhase,
                                ReadScalar<MotionTileLayerFilter, &MotionTileLayerFilter::phase>);
    _result.binding.setAccessor(
        node, "mirrorEdges", WriteMotionTileFilterMirrorEdges,
        ReadBoolean<MotionTileLayerFilter, &MotionTileLayerFilter::mirrorEdges>);
    _result.binding.setAccessor(
        node, "horizontalPhaseShift", WriteMotionTileFilterHorizontalPhaseShift,
        ReadBoolean<MotionTileLayerFilter, &MotionTileLayerFilter::horizontalPhaseShift>);
  }

  void bindBulgeFilterChannels(const BulgeFilter* node) {
    _result.binding.setAccessor(node, "horizontalRadius", WriteBulgeFilterHorizontalRadius,
                                ReadScalar<BulgeLayerFilter, &BulgeLayerFilter::horizontalRadius>);
    _result.binding.setAccessor(node, "verticalRadius", WriteBulgeFilterVerticalRadius,
                                ReadScalar<BulgeLayerFilter, &BulgeLayerFilter::verticalRadius>);
    _result.binding.setAccessor(node, "bulgeCenter.x", WriteBulgeFilterCenterX,
                                ReadScalar<BulgeLayerFilter, &BulgeLayerFilter::bulgeCenterX>);
    _result.binding.setAccessor(node, "bulgeCenter.y", WriteBulgeFilterCenterY,
                                ReadScalar<BulgeLayerFilter, &BulgeLayerFilter::bulgeCenterY>);
    _result.binding.setAccessor(node, "bulgeHeight", WriteBulgeFilterHeight,
                                ReadScalar<BulgeLayerFilter, &BulgeLayerFilter::bulgeHeight>);
    _result.binding.setAccessor(node, "pinning", WriteBulgeFilterPinning,
                                ReadBoolean<BulgeLayerFilter, &BulgeLayerFilter::pinning>);
  }

  void bindCornerPinFilterChannels(const CornerPinFilter* node) {
    _result.binding.setAccessor(
        node, "upperLeft.x", WriteCornerPinFilterUpperLeftX,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::upperLeftX>);
    _result.binding.setAccessor(
        node, "upperLeft.y", WriteCornerPinFilterUpperLeftY,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::upperLeftY>);
    _result.binding.setAccessor(
        node, "upperRight.x", WriteCornerPinFilterUpperRightX,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::upperRightX>);
    _result.binding.setAccessor(
        node, "upperRight.y", WriteCornerPinFilterUpperRightY,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::upperRightY>);
    _result.binding.setAccessor(
        node, "lowerLeft.x", WriteCornerPinFilterLowerLeftX,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::lowerLeftX>);
    _result.binding.setAccessor(
        node, "lowerLeft.y", WriteCornerPinFilterLowerLeftY,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::lowerLeftY>);
    _result.binding.setAccessor(
        node, "lowerRight.x", WriteCornerPinFilterLowerRightX,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::lowerRightX>);
    _result.binding.setAccessor(
        node, "lowerRight.y", WriteCornerPinFilterLowerRightY,
        ReadScalar<CornerPinLayerFilter, &CornerPinLayerFilter::lowerRightY>);
  }

  static void WriteDropShadowFilterOffsetX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DropShadowFilter*>(object);
    filter->setOffsetX(MixFloat(filter->offsetX(), *v, mix));
  }

  static void WriteDropShadowFilterOffsetY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DropShadowFilter*>(object);
    filter->setOffsetY(MixFloat(filter->offsetY(), *v, mix));
  }

  static void WriteDropShadowFilterBlurX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DropShadowFilter*>(object);
    filter->setBlurrinessX(MixFloat(filter->blurrinessX(), *v, mix));
  }

  static void WriteDropShadowFilterBlurY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DropShadowFilter*>(object);
    filter->setBlurrinessY(MixFloat(filter->blurrinessY(), *v, mix));
  }

  static void WriteDropShadowFilterColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DropShadowFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  static void WriteDropShadowFilterShadowOnly(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<tgfx::DropShadowFilter*>(object)->setDropsShadowOnly(*v);
  }

  void bindDropShadowFilterChannels(const DropShadowFilter* node) {
    _result.binding.setAccessor(
        node, "offsetX", WriteDropShadowFilterOffsetX,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY", WriteDropShadowFilterOffsetY,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::offsetY>);
    _result.binding.setAccessor(
        node, "blurX", WriteDropShadowFilterBlurX,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY", WriteDropShadowFilterBlurY,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::blurrinessY>);
    _result.binding.setAccessor(
        node, "color", WriteDropShadowFilterColor,
        ReadColorChannel<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::color>);
    _result.binding.setAccessor(
        node, "shadowOnly", WriteDropShadowFilterShadowOnly,
        ReadBoolean<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::dropsShadowOnly>);
  }

  static void WriteInnerShadowFilterOffsetX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::InnerShadowFilter*>(object);
    filter->setOffsetX(MixFloat(filter->offsetX(), *v, mix));
  }

  static void WriteInnerShadowFilterOffsetY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::InnerShadowFilter*>(object);
    filter->setOffsetY(MixFloat(filter->offsetY(), *v, mix));
  }

  static void WriteInnerShadowFilterBlurX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::InnerShadowFilter*>(object);
    filter->setBlurrinessX(MixFloat(filter->blurrinessX(), *v, mix));
  }

  static void WriteInnerShadowFilterBlurY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::InnerShadowFilter*>(object);
    filter->setBlurrinessY(MixFloat(filter->blurrinessY(), *v, mix));
  }

  static void WriteInnerShadowFilterColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::InnerShadowFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  static void WriteInnerShadowFilterShadowOnly(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<tgfx::InnerShadowFilter*>(object)->setInnerShadowOnly(*v);
  }

  void bindInnerShadowFilterChannels(const InnerShadowFilter* node) {
    _result.binding.setAccessor(
        node, "offsetX", WriteInnerShadowFilterOffsetX,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY", WriteInnerShadowFilterOffsetY,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::offsetY>);
    _result.binding.setAccessor(
        node, "blurX", WriteInnerShadowFilterBlurX,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY", WriteInnerShadowFilterBlurY,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::blurrinessY>);
    _result.binding.setAccessor(
        node, "color", WriteInnerShadowFilterColor,
        ReadColorChannel<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::color>);
    _result.binding.setAccessor(
        node, "shadowOnly", WriteInnerShadowFilterShadowOnly,
        ReadBoolean<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::innerShadowOnly>);
  }

  static void WriteBlendFilterColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::BlendFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  // The color matrix elements animate individually (matrix[0]..matrix[19]); each element gets
  // its own accessor instance because the runtime writer signature carries no channel name.
  template <size_t Index>
  static void WriteColorMatrixElement(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::ColorMatrixFilter*>(object);
    auto matrix = filter->matrix();
    matrix[Index] = MixFloat(matrix[Index], *v, mix);
    filter->setMatrix(matrix);
  }

  template <size_t Index>
  static bool ReadColorMatrixElement(const void* object, KeyValue* out) {
    auto* filter = static_cast<const tgfx::ColorMatrixFilter*>(object);
    *out = KeyValue{filter->matrix()[Index]};
    return true;
  }

  void bindColorMatrixFilterChannels(const pagx::ColorMatrixFilter* node) {
#define BIND_MATRIX_ELEMENT(i)                                                    \
  _result.binding.setAccessor(node, "matrix[" #i "]", WriteColorMatrixElement<i>, \
                              ReadColorMatrixElement<i>)
    BIND_MATRIX_ELEMENT(0);
    BIND_MATRIX_ELEMENT(1);
    BIND_MATRIX_ELEMENT(2);
    BIND_MATRIX_ELEMENT(3);
    BIND_MATRIX_ELEMENT(4);
    BIND_MATRIX_ELEMENT(5);
    BIND_MATRIX_ELEMENT(6);
    BIND_MATRIX_ELEMENT(7);
    BIND_MATRIX_ELEMENT(8);
    BIND_MATRIX_ELEMENT(9);
    BIND_MATRIX_ELEMENT(10);
    BIND_MATRIX_ELEMENT(11);
    BIND_MATRIX_ELEMENT(12);
    BIND_MATRIX_ELEMENT(13);
    BIND_MATRIX_ELEMENT(14);
    BIND_MATRIX_ELEMENT(15);
    BIND_MATRIX_ELEMENT(16);
    BIND_MATRIX_ELEMENT(17);
    BIND_MATRIX_ELEMENT(18);
    BIND_MATRIX_ELEMENT(19);
#undef BIND_MATRIX_ELEMENT
  }

  void bindBlendFilterChannels(const BlendFilter* node) {
    _result.binding.setAccessor(node, "color", WriteBlendFilterColor,
                                ReadColorChannel<tgfx::BlendFilter, &tgfx::BlendFilter::color>);
  }

  static void WriteNoiseFilterSize(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::NoiseFilter*>(object);
    filter->setSize(MixFloat(filter->size(), *v, mix));
  }

  static void WriteNoiseFilterDensity(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::NoiseFilter*>(object);
    filter->setDensity(MixFloat(filter->density(), *v, mix));
  }

  static void WriteNoiseFilterSeed(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::NoiseFilter*>(object);
    filter->setSeed(MixFloat(filter->seed(), *v, mix));
  }

  static void WriteNoiseFilterColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::MonoNoiseFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setColor(MixTGFXColor(filter->color(), target, mix));
  }

  static void WriteNoiseFilterFirstColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DuoNoiseFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setFirstColor(MixTGFXColor(filter->firstColor(), target, mix));
  }

  static void WriteNoiseFilterSecondColor(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::DuoNoiseFilter*>(object);
    auto target = ToTGFX(*v);
    filter->setSecondColor(MixTGFXColor(filter->secondColor(), target, mix));
  }

  static void WriteNoiseFilterOpacity(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::MultiNoiseFilter*>(object);
    filter->setOpacity(MixFloat(filter->opacity(), *v, mix));
  }

  void bindNoiseFilterChannels(const pagx::NoiseFilter* node) {
    _result.binding.setAccessor(node, "size", WriteNoiseFilterSize,
                                ReadScalar<tgfx::NoiseFilter, &tgfx::NoiseFilter::size>);
    _result.binding.setAccessor(node, "density", WriteNoiseFilterDensity,
                                ReadScalar<tgfx::NoiseFilter, &tgfx::NoiseFilter::density>);
    _result.binding.setAccessor(node, "seed", WriteNoiseFilterSeed,
                                ReadScalar<tgfx::NoiseFilter, &tgfx::NoiseFilter::seed>);
    switch (node->mode) {
      case NoiseMode::Mono:
        _result.binding.setAccessor(
            node, "color", WriteNoiseFilterColor,
            ReadColorChannel<tgfx::MonoNoiseFilter, &tgfx::MonoNoiseFilter::color>);
        break;
      case NoiseMode::Duo:
        _result.binding.setAccessor(
            node, "firstColor", WriteNoiseFilterFirstColor,
            ReadColorChannel<tgfx::DuoNoiseFilter, &tgfx::DuoNoiseFilter::firstColor>);
        _result.binding.setAccessor(
            node, "secondColor", WriteNoiseFilterSecondColor,
            ReadColorChannel<tgfx::DuoNoiseFilter, &tgfx::DuoNoiseFilter::secondColor>);
        break;
      case NoiseMode::Multi:
        _result.binding.setAccessor(
            node, "opacity", WriteNoiseFilterOpacity,
            ReadScalar<tgfx::MultiNoiseFilter, &tgfx::MultiNoiseFilter::opacity>);
        break;
    }
  }

  std::shared_ptr<tgfx::LayerFilter> convertLayerFilter(const LayerFilter* node) {
    if (!node) {
      return nullptr;
    }

    switch (node->nodeType()) {
      case NodeType::BlurFilter: {
        auto filter = static_cast<const pagx::BlurFilter*>(node);
        auto tgfxFilter =
            tgfx::BlurFilter::Make(filter->blurX, filter->blurY, ToTGFX(filter->tileMode));
        _result.binding.set(filter, tgfxFilter);
        bindBlurFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::DisplacementMapFilter: {
        auto filter = static_cast<const DisplacementMapFilter*>(node);
        auto tgfxFilter = DisplacementMapLayerFilter::Make(
            filter->useForHorizontalDisplacement, filter->maxHorizontalDisplacement,
            filter->useForVerticalDisplacement, filter->maxVerticalDisplacement,
            filter->displacementMapBehavior, filter->edgeBehavior, filter->expandOutput);
        _result.binding.set(filter, tgfxFilter);
        bindDisplacementMapFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::BrightnessContrastFilter: {
        auto filter = static_cast<const BrightnessContrastFilter*>(node);
        auto tgfxFilter = BrightnessContrastLayerFilter::Make(filter->brightness, filter->contrast);
        _result.binding.set(filter, tgfxFilter);
        bindBrightnessContrastFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::HueSaturationFilter: {
        auto filter = static_cast<const HueSaturationFilter*>(node);
        auto tgfxFilter = HueSaturationLayerFilter::Make(
            filter->hue, filter->saturation, filter->lightness, filter->colorize,
            filter->colorizeHue, filter->colorizeSaturation, filter->colorizeLightness);
        _result.binding.set(filter, tgfxFilter);
        bindHueSaturationFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::GlowFilter: {
        auto filter = static_cast<const GlowFilter*>(node);
        auto tgfxFilter =
            GlowLayerFilter::Make(filter->glowThreshold, filter->glowRadius, filter->glowIntensity);
        _result.binding.set(filter, tgfxFilter);
        bindGlowFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::MosaicFilter: {
        auto filter = static_cast<const MosaicFilter*>(node);
        auto tgfxFilter = MosaicLayerFilter::Make(filter->horizontalBlocks, filter->verticalBlocks,
                                                  filter->sharpColors);
        _result.binding.set(filter, tgfxFilter);
        bindMosaicFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::RadialBlurFilter: {
        auto filter = static_cast<const RadialBlurFilter*>(node);
        auto tgfxFilter = RadialBlurLayerFilter::Make(filter->amount, filter->center);
        _result.binding.set(filter, tgfxFilter);
        bindRadialBlurFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::CornerPinFilter: {
        auto filter = static_cast<const CornerPinFilter*>(node);
        auto tgfxFilter = CornerPinLayerFilter::Make(filter->upperLeft, filter->upperRight,
                                                     filter->lowerLeft, filter->lowerRight);
        _result.binding.set(filter, tgfxFilter);
        bindCornerPinFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::LevelsIndividualFilter: {
        auto filter = static_cast<const LevelsIndividualFilter*>(node);
        auto tgfxFilter = LevelsIndividualLayerFilter::Make(
            filter->inputBlack, filter->inputWhite, filter->gamma, filter->outputBlack,
            filter->outputWhite, filter->redInputBlack, filter->redInputWhite, filter->redGamma,
            filter->redOutputBlack, filter->redOutputWhite, filter->greenInputBlack,
            filter->greenInputWhite, filter->greenGamma, filter->greenOutputBlack,
            filter->greenOutputWhite, filter->blueInputBlack, filter->blueInputWhite,
            filter->blueGamma, filter->blueOutputBlack, filter->blueOutputWhite);
        _result.binding.set(filter, tgfxFilter);
        bindLevelsIndividualFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::BulgeFilter: {
        auto filter = static_cast<const BulgeFilter*>(node);
        auto tgfxFilter =
            BulgeLayerFilter::Make(filter->horizontalRadius, filter->verticalRadius,
                                   filter->bulgeCenter, filter->bulgeHeight, filter->pinning);
        _result.binding.set(filter, tgfxFilter);
        bindBulgeFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::MotionTileFilter: {
        auto filter = static_cast<const MotionTileFilter*>(node);
        auto tgfxFilter = MotionTileLayerFilter::Make(
            filter->tileCenter, filter->tileWidth, filter->tileHeight, filter->outputWidth,
            filter->outputHeight, filter->mirrorEdges, filter->phase, filter->horizontalPhaseShift);
        _result.binding.set(filter, tgfxFilter);
        bindMotionTileFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::DropShadowFilter: {
        auto filter = static_cast<const DropShadowFilter*>(node);
        auto tgfxFilter =
            tgfx::DropShadowFilter::Make(filter->offsetX, filter->offsetY, filter->blurX,
                                         filter->blurY, ToTGFX(filter->color), filter->shadowOnly);
        _result.binding.set(filter, tgfxFilter);
        bindDropShadowFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::InnerShadowFilter: {
        auto filter = static_cast<const pagx::InnerShadowFilter*>(node);
        auto tgfxFilter =
            tgfx::InnerShadowFilter::Make(filter->offsetX, filter->offsetY, filter->blurX,
                                          filter->blurY, ToTGFX(filter->color), filter->shadowOnly);
        _result.binding.set(filter, tgfxFilter);
        bindInnerShadowFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::BlendFilter: {
        auto filter = static_cast<const pagx::BlendFilter*>(node);
        auto tgfxFilter = tgfx::BlendFilter::Make(ToTGFX(filter->color), ToTGFX(filter->blendMode));
        _result.binding.set(filter, tgfxFilter);
        bindBlendFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::ColorMatrixFilter: {
        auto filter = static_cast<const pagx::ColorMatrixFilter*>(node);
        auto tgfxFilter = tgfx::ColorMatrixFilter::Make(filter->matrix);
        _result.binding.set(filter, tgfxFilter);
        bindColorMatrixFilterChannels(filter);
        return tgfxFilter;
      }
      case NodeType::NoiseFilter: {
        auto filter = static_cast<const pagx::NoiseFilter*>(node);
        if (filter->size <= 0.0f) {
          return nullptr;
        }
        auto tgfxBlendMode = ToTGFX(filter->blendMode);
        std::shared_ptr<tgfx::NoiseFilter> tgfxFilter;
        switch (filter->mode) {
          case NoiseMode::Mono:
            tgfxFilter = tgfx::NoiseFilter::MakeMono(
                filter->size, filter->density, ToTGFX(filter->color), filter->seed, tgfxBlendMode);
            break;
          case NoiseMode::Duo:
            tgfxFilter = tgfx::NoiseFilter::MakeDuo(
                filter->size, filter->density, ToTGFX(filter->firstColor),
                ToTGFX(filter->secondColor), filter->seed, tgfxBlendMode);
            break;
          case NoiseMode::Multi:
            tgfxFilter = tgfx::NoiseFilter::MakeMulti(filter->size, filter->density,
                                                      filter->opacity, filter->seed, tgfxBlendMode);
            break;
        }
        _result.binding.set(filter, tgfxFilter);
        bindNoiseFilterChannels(filter);
        return tgfxFilter;
      }
      default:
        return nullptr;
    }
  }

  std::unordered_map<const Layer*, std::vector<std::shared_ptr<tgfx::Layer>>>
      _tgfxLayersByPagxLayer = {};
  struct PathCacheKey {
    const PathData* data;
    float scale;
    bool operator==(const PathCacheKey& other) const {
      return data == other.data && scale == other.scale;
    }
  };
  struct PathCacheHash {
    size_t operator()(const PathCacheKey& key) const {
      auto h1 = std::hash<const void*>{}(key.data);
      auto h2 = std::hash<float>{}(key.scale);
      return h1 ^ (h2 << 1);
    }
  };
  std::unordered_map<PathCacheKey, tgfx::Path, PathCacheHash> _scaledPathCache = {};
  LayerBuildResult _result = {};
  std::vector<
      std::tuple<std::shared_ptr<tgfx::Layer>, const Layer*, const Layer*, tgfx::LayerMaskType>>
      _pendingMasks = {};
  // The mask-path layer attached to each target that carries Layer.maskPaths, so a track matte
  // on the same target can chain onto it (see resolvePendingMasks).
  std::unordered_map<tgfx::Layer*, std::shared_ptr<tgfx::Layer>> _pathMaskLayers = {};
  // Displacement map filters wait for the composition's children to finish building before
  // their map layer references resolve (the map layer may convert after the target).
  std::vector<std::tuple<std::shared_ptr<DisplacementMapLayerFilter>, const Layer*, const Layer*>>
      _pendingDisplacementMaps = {};
  // The composition size each layer node directly lives in, recorded during builds so
  // legacyBoundsSize() can resolve the shape/text getBounds semantics at any later time.
  std::unordered_map<const Layer*, std::pair<float, float>> _containingSizeByPagxLayer = {};
  // Maps pagx Image node pointers to their tgfx::Image wrappers. The raw pointer keys are stable
  // as long as the document's node vector is not structurally modified. If the document undergoes
  // structural changes (node additions/removals via notifyChange), callers must call
  // invalidateAllImages() to prevent dangling-pointer lookups.
  const PAGXDocument* _document = nullptr;
  std::unordered_map<const Image*, std::shared_ptr<tgfx::Image>> _imageCache = {};
  // TextBlob fingerprint cache. Keyed by FNV-1a 64-bit hash over every BuildTextBlob input.
  // glyphSum acts as a secondary check guarding against the (vanishingly rare) hash collision.
  // Sharing the same TextBlob shared_ptr across many Text nodes is what reclaims the bulk of
  // the per-Text glyph-path memory cost we observed at 0% reuse before the cache was added.
  struct TextBlobCacheEntry {
    size_t glyphSum = 0;
    std::shared_ptr<tgfx::TextBlob> textBlob;
    std::vector<tgfx::Point> anchors;
  };
  std::unordered_map<uint64_t, TextBlobCacheEntry> _textBlobCache = {};
};

// Runtime build variant. Adds the "live" runtime structure the static base omits:
//   - Composition slots are left empty for the runtime PAGComposition to populate per-slot.
//   - Each Text is wired to a TextHolder so ViewModel/Animation can reshape it at draw time.
// Used by PAGScene / PAGComposition (BuildForRuntime / BuildCompositionSubtree / BuildLayerInto /
// RefreshLayerInPlace). The static base is used for one-shot rendering (CLI / optimizer / export).
class RuntimeLayerBuilderContext : public LayerBuilderContext {
 protected:
  std::shared_ptr<tgfx::Layer> convertComposition(const Composition* comp) override {
    if (!comp) {
      return nullptr;
    }
    // Empty slot: the runtime PAGComposition fills it with its own per-slot subtree so multiple
    // Layers referencing the same Composition keep independent playback state.
    return tgfx::Layer::Make();
  }

  std::shared_ptr<tgfx::VectorGroup> convertTextBox(const TextBox* node) override {
    // Collect child Texts first. If there are none, the box has nothing to reshape and no holder is
    // needed — skip the shared-holder setup so an empty TextBox does not register a no-op holder.
    std::vector<Text*> childText = {};
    std::vector<tgfx::Matrix> matrices = {};
    TextLayout::CollectTextElements(node->elements, childText, matrices);
    if (childText.empty()) {
      return convertGroup(node);
    }
    // Build one shared TextHolder for the box: all child Texts share a single line-breaking layout,
    // so they reshape together. Capture each child's inverse matrix and the box padding so a reshape
    // reproduces the same coordinate transform as the layout pass. The context is published on the
    // instance for the duration of the subtree build so wireTextRuntime() can read it as each child
    // Text is converted (Texts may sit under intermediate Groups), then cleared on return.
    TextBoxConvertContext context = {};
    context.holder = std::make_shared<TextHolder>(MakeTextBoxTypesetParams(node, childText));
    bool hasPadding = !node->padding.isZero();
    context.paddingLeft = hasPadding ? node->padding.left : 0.0f;
    context.paddingTop = hasPadding ? node->padding.top : 0.0f;
    for (size_t i = 0; i < childText.size(); i++) {
      tgfx::Matrix inverse = {};
      if (matrices[i].invert(&inverse)) {
        context.inverseMatrices[childText[i]] = inverse;
      }
    }
    const TextBoxConvertContext* previous = _textBoxContext;
    _textBoxContext = &context;
    auto group = convertGroup(node);
    _textBoxContext = previous;
    group = wrapTextBoxBackground(node, group);
    _result.binding.registerTextHolder(context.holder);
    // Container-level layout channels (spec 6.5) route through a runtime target on the TextBox
    // node so justification / leading / box geometry can be animated or ViewModel-bound.
    _result.binding.setTarget(node, std::make_unique<TextBoxRuntimeTarget>(context.holder));
    return group;
  }

  void wireTextRuntime(Text* node, TextRuntimeTarget* target) override {
    const TextBoxConvertContext* textBoxContext = _textBoxContext;
    if (textBoxContext != nullptr && textBoxContext->holder != nullptr) {
      // TextBox child: attach to the box's shared holder with the child's inverse matrix and the
      // box padding so a reshape reproduces the same coordinate transform as layout.
      tgfx::Matrix inverse = {};
      auto it = textBoxContext->inverseMatrices.find(node);
      if (it != textBoxContext->inverseMatrices.end()) {
        inverse = it->second;
      }
      textBoxContext->holder->addEntry(node, target, MakeGlyphParams(node), inverse,
                                       textBoxContext->paddingLeft, textBoxContext->paddingTop);
      target->holder = textBoxContext->holder;
    } else {
      // Standalone Text: its own holder, identity matrix, no padding.
      auto holder = std::make_shared<TextHolder>(MakeStandaloneParams(node));
      holder->addEntry(node, target, MakeGlyphParams(node), tgfx::Matrix::I(), 0.0f, 0.0f);
      _result.binding.registerTextHolder(holder);
      target->holder = holder;
    }
  }

 private:
  // Active TextBox context during convertTextBox's subtree build; null outside it. Read by
  // wireTextRuntime to attach a child Text to the box's shared holder. Saved/restored around the
  // subtree build so it is robust even if TextBoxes were ever nested.
  const TextBoxConvertContext* _textBoxContext = nullptr;
};

// Public API implementation

std::shared_ptr<tgfx::Layer> LayerBuilder::Build(PAGXDocument* document) {
  if (document == nullptr) {
    return nullptr;
  }
  if (!document->isLayoutApplied()) {
    LOGE("LayerBuilder::Build() called before applyLayout(). Call document->applyLayout() first.");
    DEBUG_ASSERT(false);
    return nullptr;
  }

  LayerBuilderContext context;
  return context.build(*document);
}

LayerBuildResult LayerBuilder::BuildWithMap(PAGXDocument* document) {
  if (document == nullptr) {
    return {};
  }
  if (!document->isLayoutApplied()) {
    LOGE(
        "LayerBuilder::BuildWithMap() called before applyLayout(). Call document->applyLayout() "
        "first.");
    DEBUG_ASSERT(false);
    return {};
  }

  LayerBuilderContext context;
  return context.buildWithMap(*document);
}

// LayerBuilderSession PImpl: owns the LayerBuilderContext and a non-owning pointer back to the
// PAGXDocument so rebuildForFilePath() can re-enumerate Image nodes and affected layers.
// Lifetime guarantee: PAGXView always destroys builderSession before document (both in
// parsePAGX() and in the destructor's member destruction order), so this pointer never dangles.
struct LayerBuilderSession::Impl {
  LayerBuilderContext context;
  PAGXDocument* document = nullptr;
};

LayerBuilderSession::LayerBuilderSession() : impl(std::make_unique<Impl>()) {
}

LayerBuilderSession::~LayerBuilderSession() = default;

LayerBuildResult LayerBuilderSession::build(PAGXDocument* document) {
  if (document == nullptr) {
    return {};
  }
  if (!document->isLayoutApplied()) {
    LOGE(
        "LayerBuilderSession::build() called before applyLayout(). Call "
        "document->applyLayout() first.");
    DEBUG_ASSERT(false);
    return {};
  }
  impl->document = document;
  return impl->context.buildWithMap(*document);
}

void LayerBuilderSession::invalidateAllImages() {
  impl->context.invalidateAllImages();
}

size_t LayerBuilderSession::rebuildForFilePath(const std::string& filePath) {
  if (!impl->document || filePath.empty()) {
    return 0;
  }
  // Evict the cached tgfx::Image for every Image node backing this filePath so the next call
  // into convertImagePattern() re-reads the node's runtimeImage for the updated image.
  impl->context.invalidateImagesByFilePath(*impl->document, filePath);

  const auto& affectedLayers = impl->document->findLayersByImageFilePath(filePath);
  if (affectedLayers.empty()) {
    return 0;
  }
  size_t rebuiltCount = 0;
  for (const auto* pagxLayer : affectedLayers) {
    auto tgfxLayers = impl->context.getTgfxLayers(pagxLayer);
    for (const auto& tgfxLayer : tgfxLayers) {
      if (impl->context.rebuildVectorContents(pagxLayer, tgfxLayer.get())) {
        ++rebuiltCount;
      }
    }
  }
  return rebuiltCount;
}

std::vector<std::shared_ptr<tgfx::Layer>> LayerBuilderSession::getTgfxLayersByImageFilePath(
    const std::string& filePath) const {
  if (!impl->document || filePath.empty()) {
    return {};
  }
  const auto& affectedLayers = impl->document->findLayersByImageFilePath(filePath);
  if (affectedLayers.empty()) {
    return {};
  }
  std::vector<std::shared_ptr<tgfx::Layer>> result;
  for (const auto* pagxLayer : affectedLayers) {
    auto tgfxLayers = impl->context.getTgfxLayers(pagxLayer);
    result.insert(result.end(), tgfxLayers.begin(), tgfxLayers.end());
  }
  return result;
}

std::vector<std::shared_ptr<tgfx::Layer>> LayerBuilderSession::getTgfxLayers(
    const Layer* pagxLayer) const {
  return impl->context.getTgfxLayers(pagxLayer);
}

LayerBuildResult LayerBuilder::BuildForRuntime(PAGXDocument* document) {
  if (document == nullptr) {
    return {};
  }
  if (!document->isLayoutApplied()) {
    LOGE(
        "LayerBuilder::BuildForRuntime() called before applyLayout(). Call "
        "document->applyLayout() first.");
    DEBUG_ASSERT(false);
    return {};
  }
  RuntimeLayerBuilderContext context;
  return context.buildWithMap(*document);
}

LayerBuildResult LayerBuilder::BuildCompositionSubtree(const Composition* composition) {
  if (composition == nullptr) {
    return {};
  }
  RuntimeLayerBuilderContext context;
  // Slot's recursive children build their own subtrees independently.
  return context.buildSubtree(composition);
}

bool LayerBuilder::RefreshLayerInPlace(const Layer* node, RuntimeBinding* binding,
                                       const PAGXDocument* document) {
  if (node == nullptr || binding == nullptr) {
    return false;
  }
  RuntimeLayerBuilderContext context;
  context.setDocument(document);
  return context.refreshLayerInPlace(node, binding);
}

std::shared_ptr<tgfx::Layer> LayerBuilder::BuildLayerInto(const Layer* node,
                                                          RuntimeBinding* binding,
                                                          const PAGXDocument* document) {
  if (node == nullptr || binding == nullptr) {
    return nullptr;
  }
  RuntimeLayerBuilderContext context;
  context.setDocument(document);
  return context.buildLayerInto(node, binding);
}

std::shared_ptr<PAGImage> LayerBuilder::GetNodeRuntimeImage(const Image* node) {
  return node != nullptr ? node->runtimeImage : nullptr;
}

std::shared_ptr<tgfx::Image> LayerBuilder::GetTGFXImage(const std::shared_ptr<PAGImage>& image) {
  return image ? image->_tgfxImage : nullptr;
}
}  // namespace pagx
