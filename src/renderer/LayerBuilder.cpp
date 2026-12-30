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
#include <cmath>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include "ToTGFX.h"
#include "base/utils/Log.h"
#include "pagx/LayoutContext.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayoutResult.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/Node.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/LayoutRuntime.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/runtime/MixUtils.h"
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
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/NodeLimits.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/utils/TextureFilterUtils.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/TextHolder.h"
#include "tgfx/core/ColorSpace.h"
#include "tgfx/core/CustomTypeface.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/Shape.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/TextBlobBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/LayerMaskType.h"
#include "tgfx/layers/LayerPaint.h"
#include "tgfx/layers/LayerType.h"
#include "tgfx/layers/StrokeAlign.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/filters/BlendFilter.h"
#include "tgfx/layers/filters/BlurFilter.h"
#include "tgfx/layers/filters/ColorMatrixFilter.h"
#include "tgfx/layers/filters/DropShadowFilter.h"
#include "tgfx/layers/filters/InnerShadowFilter.h"
#include "tgfx/layers/filters/LayerFilter.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/filters/TextureFilter.h"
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

bool IsLayerLayoutSizeChannel(const Node* node, const std::string& channel) {
  return node != nullptr && node->nodeType() == NodeType::Layer &&
         (channel == "width" || channel == "height");
}

bool RuntimeBinding::apply(const Node* node, const std::string& channel, const KeyValue& value,
                           float mix, const void* source) const {
  auto it = targets.find(node);
  if (it == targets.end()) {
    // A miss is legitimate when a cached target was removed from the binding after cache
    // population (e.g. a Layer targeted by a top-level timeline is deleted without resetting the
    // timeline's resolved cache). Fail gracefully.
    return false;
  }
  if (layoutRuntime != nullptr && IsLayerLayoutSizeChannel(node, channel)) {
    return layoutRuntime->writeLayerSize(static_cast<const Layer*>(node), channel, value, mix,
                                         source);
  }
  bool applied = it->second->apply(channel, value, mix);
  if (applied && it->second->applyLayoutGeometry != nullptr) {
    it->second->visualOverrides.insert(channel);
    it->second->addChannelSource(channel, source);
    if (layoutRuntime != nullptr && it->second->textShapingTarget) {
      layoutRuntime->invalidateText();
    }
  }
  return applied;
}

void RuntimeBinding::releaseSource(const void* source, const Node* node,
                                   const std::string& channel) {
  if (node == nullptr) {
    return;
  }
  if (layoutRuntime != nullptr && IsLayerLayoutSizeChannel(node, channel)) {
    layoutRuntime->releaseSizeSource(static_cast<const Layer*>(node), channel, source);
    return;
  }
  auto it = targets.find(node);
  if (it == targets.end() || it->second->applyLayoutGeometry == nullptr) {
    return;
  }
  auto* target = it->second.get();
  if (!target->removeChannelSource(channel, source)) {
    return;
  }
  target->visualOverrides.erase(channel);
  target->releaseChannel(channel);
  if (layoutRuntime != nullptr) {
    layoutRuntime->invalidateGeometry();
  }
}

void RuntimeBinding::bindLayoutGeometry(const Node* node, const LayoutNode* layoutNode,
                                        LayoutGeometryWriter writer) {
  if (node == nullptr || layoutNode == nullptr || writer == nullptr) {
    return;
  }
  auto* target = ensureTarget(node);
  if (target->applyLayoutGeometry == nullptr) {
    layoutTargets.push_back(target);
  }
  target->layoutNode = layoutNode;
  target->applyLayoutGeometry = writer;
}

void RuntimeBinding::commitLayout(
    const LayoutContext& context,
    const std::unordered_map<const LayoutNode*, LayoutResult>& results) {
  for (auto* target : layoutTargets) {
    if (target->layoutNode == nullptr || target->applyLayoutGeometry == nullptr) {
      continue;
    }
    auto it = results.find(target->layoutNode);
    if (it != results.end()) {
      target->applyLayoutGeometry(target, &context, it->second);
    }
  }
  syncMaskVisibility();
}

void RuntimeBinding::unregisterTarget(RuntimeTarget* target) {
  if (target == nullptr) {
    return;
  }
  layoutTargets.erase(std::remove(layoutTargets.begin(), layoutTargets.end(), target),
                      layoutTargets.end());
  std::vector<std::shared_ptr<TextHolder>> stillAlive;
  for (auto& holder : textHolders) {
    if (holder != nullptr && !holder->removeTarget(target)) {
      stillAlive.push_back(std::move(holder));
    }
  }
  textHolders = std::move(stillAlive);
}

RuntimeTarget* RuntimeBinding::setTarget(const Node* node, std::unique_ptr<RuntimeTarget> target) {
  if (node == nullptr || target == nullptr) {
    return nullptr;
  }
  auto it = targets.find(node);
  if (it != targets.end()) {
    unregisterTarget(it->second.get());
    targets.erase(it);
  }
  untrackPlaceholder(node);
  auto* raw = target.get();
  targets[node] = std::move(target);
  return raw;
}

void RuntimeBinding::remove(const Node* node) {
  if (node == nullptr) {
    return;
  }
  bool isLayer = node->nodeType() == NodeType::Layer;
  if (isLayer) {
    removeMaskLinksForNode(node);
  }
  auto it = targets.find(node);
  if (it != targets.end()) {
    unregisterTarget(it->second.get());
    targets.erase(it);
  }
  untrackPlaceholder(node);
  std::vector<std::shared_ptr<TextHolder>> stillAlive;
  for (auto& holder : textHolders) {
    if (holder != nullptr && !holder->removeNode(node)) {
      stillAlive.push_back(std::move(holder));
    }
  }
  textHolders = std::move(stillAlive);
  if (isLayer) {
    syncMaskVisibility();
  }
}

static bool IsInvertedMaskType(tgfx::LayerMaskType type) {
  return type == tgfx::LayerMaskType::AlphaInverted ||
         type == tgfx::LayerMaskType::LuminanceInverted ||
         type == tgfx::LayerMaskType::ContourInverted;
}

void RuntimeBinding::addMaskLink(const Layer* owner, const Layer* mask, tgfx::LayerMaskType type) {
  if (owner == nullptr || mask == nullptr) {
    return;
  }
  maskLinks.erase(std::remove_if(maskLinks.begin(), maskLinks.end(),
                                 [owner](const MaskLink& link) { return link.owner == owner; }),
                  maskLinks.end());
  MaskLink link = {};
  link.owner = owner;
  link.mask = mask;
  link.type = type;
  maskLinks.push_back(link);
}

static void DetachOwnerMask(RuntimeBinding* binding, const Layer* owner, bool detached) {
  if (binding == nullptr || owner == nullptr || detached) {
    return;
  }
  auto* ownerTarget = binding->getTarget(owner);
  if (ownerTarget == nullptr) {
    return;
  }
  auto ownerLayer = ownerTarget->getObject<tgfx::Layer>();
  if (ownerLayer != nullptr) {
    ownerLayer->setMask(nullptr);
  }
}

void RuntimeBinding::removeMaskLinksForOwner(const Node* owner) {
  if (owner == nullptr || maskLinks.empty()) {
    return;
  }
  bool removed = false;
  for (size_t i = 0; i < maskLinks.size();) {
    if (maskLinks[i].owner != owner) {
      ++i;
      continue;
    }
    DetachOwnerMask(this, maskLinks[i].owner, maskLinks[i].detached);
    maskLinks.erase(maskLinks.begin() + static_cast<ptrdiff_t>(i));
    removed = true;
  }
  if (removed) {
    syncMaskVisibility();
  }
}

void RuntimeBinding::removeMaskLinksForNode(const Node* node) {
  if (node == nullptr || maskLinks.empty()) {
    return;
  }
  bool removed = false;
  for (size_t i = 0; i < maskLinks.size();) {
    auto& link = maskLinks[i];
    if (link.owner != node && link.mask != node) {
      ++i;
      continue;
    }
    DetachOwnerMask(this, link.owner, link.detached);
    maskLinks.erase(maskLinks.begin() + static_cast<ptrdiff_t>(i));
    removed = true;
  }
  if (removed) {
    syncMaskVisibility();
  }
}

void RuntimeBinding::syncMaskVisibility() {
  struct MaskState {
    bool maskVisible = false;
    bool maskBlocks = false;
  };
  std::unordered_map<RuntimeTarget*, MaskState> states = {};
  for (auto& link : maskLinks) {
    auto* ownerTarget = getTarget(link.owner);
    auto* maskTarget = getTarget(link.mask);
    if (ownerTarget == nullptr || maskTarget == nullptr) {
      continue;
    }
    auto ownerLayer = ownerTarget->getObject<tgfx::Layer>();
    auto maskLayer = maskTarget->getObject<tgfx::Layer>();
    if (ownerLayer == nullptr || maskLayer == nullptr) {
      continue;
    }
    if (maskTarget->derivedClipEmpty()) {
      if (!link.detached) {
        ownerLayer->setMask(nullptr);
        link.detached = true;
      }
      if (!IsInvertedMaskType(link.type)) {
        states[ownerTarget].maskBlocks = true;
      }
    } else {
      if (link.detached) {
        ownerLayer->setMask(maskLayer);
        ownerLayer->setMaskType(link.type);
        link.detached = false;
      }
      states[maskTarget].maskVisible = true;
    }
  }
  for (auto* target : layoutTargets) {
    auto it = states.find(target);
    bool maskVisible = it != states.end() && it->second.maskVisible;
    bool maskBlocks = it != states.end() && it->second.maskBlocks;
    target->updateMaskState(maskVisible, maskBlocks);
  }
}

bool RuntimeBinding::effectiveGlyph(const Text* node, TextGlyphParams* out) const {
  if (node == nullptr || out == nullptr) {
    return false;
  }
  for (const auto& holder : textHolders) {
    if (holder != nullptr && holder->getGlyph(node, out)) {
      return true;
    }
  }
  return false;
}

void RuntimeBinding::flushTextHolders(FontConfig* fontConfig, const LayoutContext* context) {
  for (const auto& holder : textHolders) {
    if (holder != nullptr) {
      holder->flush(fontConfig, context);
    }
  }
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

// Returns true if the matrix is a 2D affine transform plus an optional Z translation.
static bool IsPlanarAffine(const Matrix3D& matrix) {
  return matrix.getRowColumn(0, 2) == 0 && matrix.getRowColumn(1, 2) == 0 &&
         matrix.getRowColumn(2, 0) == 0 && matrix.getRowColumn(2, 1) == 0 &&
         matrix.getRowColumn(2, 2) == 1 && matrix.getRowColumn(3, 0) == 0 &&
         matrix.getRowColumn(3, 1) == 0 && matrix.getRowColumn(3, 2) == 0 &&
         matrix.getRowColumn(3, 3) == 1;
}

static tgfx::Matrix PlanarMatrix(const Matrix3D& matrix) {
  return tgfx::Matrix::MakeAll(matrix.getRowColumn(0, 0), matrix.getRowColumn(0, 1),
                               matrix.getRowColumn(0, 3), matrix.getRowColumn(1, 0),
                               matrix.getRowColumn(1, 1), matrix.getRowColumn(1, 3));
}

// Returns Translate(x, y) * matrix.
static Matrix3D ApplyLayoutPosition(const Matrix3D& matrix, float x, float y) {
  if (x == 0 && y == 0) {
    return matrix;
  }
  Matrix3D result = matrix;
  for (int column = 0; column < 4; ++column) {
    auto w = matrix.getRowColumn(3, column);
    result.setRowColumn(0, column, matrix.getRowColumn(0, column) + x * w);
    result.setRowColumn(1, column, matrix.getRowColumn(1, column) + y * w);
  }
  return result;
}

// Runtime target for a Layer's tgfx::Layer that keeps one local transform pose shared by the x / y
// / z, transform component (rotation / scale / skew / perspective), matrix and matrix3D channels.
// Each write mixes only the part of the pose its channel drives (current = Mix(current, target,
// mix)), so anything no source drives keeps its current value and the latest write wins. The anchor
// channels keep the pivot in separate state and apply it when the pose is published. While the
// pose comes from components (authored or written ones), they are kept as values, so a zero scale
// or a rotation beyond 180 degrees survives later writes; a matrix or matrix3D write replaces the
// pose with a matrix, which is decomposed again by the next component write. The layout-generated
// position is composed outside of the pose. Channels other than the transform fall through to the
// base RuntimeTarget writer table.
struct LayerRuntimeTarget : RuntimeTarget {
  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (channel == "x" || channel == "y" || channel == "z") {
      return applyTranslation(TranslationAxis(channel), value, mix);
    }
    if (channel == "matrix") {
      return applyMatrix(value, mix);
    }
    if (channel == "matrix3D") {
      return applyMatrix3D(value, mix);
    }
    if (channel == "visible") {
      const auto* v = std::get_if<bool>(&value);
      if (v == nullptr) {
        return false;
      }
      writtenVisible = *v;
      publishVisible();
      return true;
    }
    if (IsAnchorChannel(channel)) {
      return applyAnchor(channel, value, mix);
    }
    auto component = Matrix3DComponent::RotateX;
    if (Matrix3DComponentFromChannel(channel, &component)) {
      return applyComponent(component, value, mix);
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  bool hasWriter(const std::string& channel) const override {
    auto component = Matrix3DComponent::RotateX;
    if (channel == "x" || channel == "y" || channel == "z" || channel == "matrix" ||
        channel == "matrix3D" || IsAnchorChannel(channel) ||
        Matrix3DComponentFromChannel(channel, &component)) {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }

  // Reads x / y / z and the transform components back from the pose, excluding the layout position.
  // The anchor is the exception: it is a free parameter of the pose (a different anchor plus a
  // matching translation renders the same matrix), so it is read from its own state. Other channels
  // fall through to the base reader table.
  bool read(const std::string& channel, KeyValue* out) const override {
    if (out == nullptr) {
      return false;
    }
    if (IsAnchorChannel(channel)) {
      *out =
          KeyValue{channel == "anchor.z" ? anchorZ : (channel == "anchor.x" ? anchor.x : anchor.y)};
      return true;
    }
    if (channel == "x" || channel == "y" || channel == "z") {
      auto axis = TranslationAxis(channel);
      float result = 0;
      if (isTranslationMasked(axis) || !readTranslation(axis, &result)) {
        return false;
      }
      *out = KeyValue{result};
      return true;
    }
    auto component = Matrix3DComponent::RotateX;
    if (Matrix3DComponentFromChannel(channel, &component)) {
      Matrix3DComponents current = {};
      if (hasStaticMatrix || hasStaticMatrix3D || !currentComponents(&current)) {
        return false;
      }
      *out = KeyValue{static_cast<float>(*Matrix3DComponentValue(&current, component))};
      return true;
    }
    return RuntimeTarget::read(channel, out);
  }

  // Seeds the pose from the node's authored transform and publishes it to the layer. A non-identity
  // matrix3D is the complete local transform; otherwise a non-identity matrix is lifted with z;
  // otherwise x / y / z and the transform components are composed. The authored transform that
  // takes precedence also masks the channels it overrides.
  void initTransform(const Layer* node, const LayoutResult& result) {
    sourceNode = node;
    writtenVisible = node->visible;
    clipEmpty = false;
    hasDerivedClip = false;
    // A non-finite matrix is ignored by BuildLayerTransform3DWithAnchor, so it must not mask the channels
    // it would have overridden either.
    hasStaticMatrix3D = !node->matrix3D.isIdentity() && IsFiniteMatrix3D(node->matrix3D);
    hasStaticMatrix = !node->matrix.isIdentity() && IsFiniteMatrix(node->matrix);
    auto position = result.position();
    layoutX = std::isnan(position.x) ? 0 : position.x;
    layoutY = std::isnan(position.y) ? 0 : position.y;
    hasComponents = !hasStaticMatrix3D && !hasStaticMatrix;
    anchor = node->anchor;
    anchorZ = node->anchorZ;
    if (hasComponents) {
      LayerTransformComponents(node, &components, &pose);
    } else {
      pose = ComposeLayerTransform3DWithoutAnchor(node);
    }
    publish();
    applyClip(result);
  }

  void applyLayout(const LayoutResult& result) {
    float x = std::isnan(result.layoutX) ? 0 : result.layoutX;
    float y = std::isnan(result.layoutY) ? 0 : result.layoutY;
    if (x != layoutX || y != layoutY) {
      layoutX = x;
      layoutY = y;
      publish();
    }
    applyClip(result);
  }

  bool derivedClipEmpty() const override {
    return clipEmpty;
  }

  // Called after layout commits when mask links change. A layer acting as a mask must stay visible
  // for TGFX's hasValidMask; an owner blocked by an empty normal mask must hide.
  void updateMaskState(bool maskVisible, bool maskBlocks) override {
    if (maskVisibleOverride == maskVisible && maskBlocksOrigin == maskBlocks && !maskVisible &&
        !maskBlocks) {
      return;
    }
    maskVisibleOverride = maskVisible;
    maskBlocksOrigin = maskBlocks;
    publishVisible();
  }

 private:
  const Layer* sourceNode = nullptr;
  bool writtenVisible = true;
  bool hasDerivedClip = false;
  bool clipEmpty = false;
  bool maskVisibleOverride = false;
  bool maskBlocksOrigin = false;
  Matrix3D pose = {};
  Matrix3DComponents components = {};
  bool hasComponents = false;
  float layoutX = 0;
  float layoutY = 0;
  bool hasStaticMatrix = false;
  bool hasStaticMatrix3D = false;
  Point anchor = {};
  float anchorZ = 0.0f;
  bool rejectedMaskedWriteLogged = false;
  bool rejectedComponentWriteLogged = false;
  bool rejectedValueLogged = false;

  static int TranslationAxis(const std::string& channel) {
    return channel == "x" ? 0 : (channel == "y" ? 1 : 2);
  }

  static bool IsAnchorChannel(const std::string& channel) {
    return channel == "anchor.x" || channel == "anchor.y" || channel == "anchor.z";
  }

  // The anchor is not part of the composable pose, so a write only mixes it into its own state and
  // republishes; it neither masks nor is masked by a static matrix or matrix3D.
  bool applyAnchor(const std::string& channel, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr || !std::isfinite(*v)) {
      return false;
    }
    if (channel == "anchor.z") {
      anchorZ = MixFloat(anchorZ, *v, mix);
    } else if (channel == "anchor.x") {
      anchor.x = MixFloat(anchor.x, *v, mix);
    } else {
      anchor.y = MixFloat(anchor.y, *v, mix);
    }
    publish();
    return true;
  }

  bool isTranslationMasked(int axis) const {
    return hasStaticMatrix3D || (axis < 2 && hasStaticMatrix);
  }

  // Returns the components the pose is made of, decomposing a matrix pose if necessary.
  bool currentComponents(Matrix3DComponents* result) const {
    if (hasComponents) {
      *result = components;
      return true;
    }
    return Matrix3DComponentsFromMatrix(pose, result);
  }

  // The translation column holds the translation unscaled only for an affine pose whose homogeneous
  // scale is 1; anything else has to go through decomposition.
  bool storesTranslationInColumn() const {
    return !HasPerspective(pose) && pose.getRowColumn(3, 3) == 1;
  }

  // Reads the translation component of the pose. A matrix pose without perspective stores it in
  // the translation column, which is read directly to avoid decomposition round-off.
  bool readTranslation(int axis, float* value) const {
    if (hasComponents) {
      *value = static_cast<float>(components.translate[axis]);
      return true;
    }
    if (storesTranslationInColumn()) {
      *value = pose.getRowColumn(axis, 3);
      return true;
    }
    DecomposedMatrix3D decomposed = {};
    if (!DecomposeMatrix3D(pose, &decomposed)) {
      return false;
    }
    *value = static_cast<float>(decomposed.translate[axis]);
    return true;
  }

  // Replaces the translation component of the pose, so the translation is applied inside the
  // perspective projection. A matrix pose without perspective writes the translation column
  // directly, which gives the same result without decomposition round-off.
  bool applyTranslation(int axis, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr || !std::isfinite(*v)) {
      return false;
    }
    if (isTranslationMasked(axis)) {
      // Log once: an animation or binding driving a channel a static matrix overrides otherwise
      // fails silently every frame.
      if (!rejectedMaskedWriteLogged) {
        LOGE("LayerRuntimeTarget: ignored a translation write overridden by the static matrix.");
        rejectedMaskedWriteLogged = true;
      }
      return false;
    }
    if (hasComponents) {
      auto next = components;
      next.translate[axis] = MixFloat(static_cast<float>(next.translate[axis]), *v, mix);
      return commitComponents(next);
    }
    if (storesTranslationInColumn()) {
      pose.setRowColumn(axis, 3, MixFloat(pose.getRowColumn(axis, 3), *v, mix));
      publish();
      return true;
    }
    DecomposedMatrix3D decomposed = {};
    Matrix3D matrix = {};
    if (!DecomposeMatrix3D(pose, &decomposed)) {
      return false;
    }
    decomposed.translate[axis] = MixFloat(static_cast<float>(decomposed.translate[axis]), *v, mix);
    if (!RecomposeMatrix3D(decomposed, &matrix)) {
      return false;
    }
    pose = matrix;
    publish();
    return true;
  }

  // Mixes the pose toward the 2D matrix lifted with the current Z translation, so at full mix the
  // matrix replaces the whole local transform except the Z translation; any 3D rotation, scale or
  // perspective in the pose is reset. A planar pose mixes in 2D, matching the plain 2D matrix
  // interpolation; a pose already carrying a 3D transform mixes in 3D. A matrix with a non-finite
  // field is rejected, matching the other transform writers.
  bool applyMatrix(const KeyValue& value, float mix) {
    const auto* v = std::get_if<Matrix>(&value);
    if (v == nullptr || hasStaticMatrix3D || !std::isfinite(v->a) || !std::isfinite(v->b) ||
        !std::isfinite(v->c) || !std::isfinite(v->d) || !std::isfinite(v->tx) ||
        !std::isfinite(v->ty)) {
      return false;
    }
    // Keep the translation through the homogeneous scale when it can be read; a singular pose
    // cannot be decomposed, and dropping the write would freeze the layer on that sample.
    float z = pose.getRowColumn(2, 3);
    readTranslation(2, &z);
    if (IsPlanarAffine(pose)) {
      auto mixed = MixTGFXMatrix(PlanarMatrix(pose), ToTGFX(*v), mix);
      pose = LiftMatrixToMatrix3D(FromTGFX(mixed), z);
    } else {
      pose = LerpMatrix3D(pose, LiftMatrixToMatrix3D(*v, z), mix);
    }
    hasComponents = false;
    publish();
    return true;
  }

  bool applyMatrix3D(const KeyValue& value, float mix) {
    const auto* v = std::get_if<Matrix3D>(&value);
    if (v == nullptr) {
      return false;
    }
    // A finite singular pose is still a valid animation sample. Only a degenerate projection of the
    // content plane has no drawable area; collapsing the Z axis alone can leave that plane intact.
    auto mixed = LerpMatrix3D(pose, *v, mix);
    if (!IsFiniteMatrix3D(mixed)) {
      LOGE("LayerRuntimeTarget: rejected a non-finite matrix3D value.");
      return false;
    }
    pose = mixed;
    hasComponents = false;
    publish();
    return true;
  }

  // Writes one transform component. A matrix pose is first decomposed into components, which fails
  // if it cannot be decomposed or carries perspective other than a Z distance.
  bool applyComponent(Matrix3DComponent component, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr || !std::isfinite(*v)) {
      return false;
    }
    // A negative distance is not a projection. The perspective blend folds it into "no projection"
    // along with the d -> infinity end, so reject it here rather than write a cleared projection.
    if (component == Matrix3DComponent::PerspectiveDistance && *v < 0.0f) {
      if (!rejectedValueLogged) {
        LOGE("LayerRuntimeTarget: rejected a negative perspective distance.");
        rejectedValueLogged = true;
      }
      return false;
    }
    if (hasStaticMatrix || hasStaticMatrix3D) {
      if (!rejectedMaskedWriteLogged) {
        LOGE("LayerRuntimeTarget: ignored a component write overridden by the static matrix.");
        rejectedMaskedWriteLogged = true;
      }
      return false;
    }
    Matrix3DComponents next = {};
    if (!currentComponents(&next)) {
      if (!rejectedComponentWriteLogged) {
        LOGE("LayerRuntimeTarget: rejected a component write on a non-decomposable pose.");
        rejectedComponentWriteLogged = true;
      }
      return false;
    }
    auto* field = Matrix3DComponentValue(&next, component);
    // A perspective distance mixes its projection coefficient, so a crossfade or a weighted data
    // bind moves the projection at the same rate as a keyframe blend does.
    if (component == Matrix3DComponent::PerspectiveDistance) {
      *field = MixPerspectiveDistance(static_cast<float>(*field), *v, mix);
    } else {
      *field = MixFloat(static_cast<float>(*field), *v, mix);
    }
    return commitComponents(next);
  }

  bool commitComponents(const Matrix3DComponents& next) {
    Matrix3D matrix = {};
    if (!ComposeMatrix3DComponents(next, &matrix)) {
      LOGE("LayerRuntimeTarget: rejected an uncomposable transform component value.");
      return false;
    }
    components = next;
    hasComponents = true;
    pose = matrix;
    publish();
    return true;
  }

  void publish() {
    auto* layer = static_cast<tgfx::Layer*>(const_cast<void*>(rawObject()));
    if (layer == nullptr) {
      return;
    }
    // The anchor is applied once here, after the pose is final: T(anchor) * pose * T(-anchor).
    // Layout position stays outside the local transform.
    const auto anchored = ApplyAnchorToMatrix(pose, anchor, anchorZ);
    layer->setMatrix3D(ToTGFX3D(ApplyLayoutPosition(anchored, layoutX, layoutY)));
  }

  void publishVisible() {
    auto* layer = static_cast<tgfx::Layer*>(const_cast<void*>(rawObject()));
    if (layer == nullptr) {
      return;
    }
    bool visible = writtenVisible && !clipEmpty && !maskBlocksOrigin;
    if (maskVisibleOverride) {
      visible = true;
    }
    if (layer->visible() != visible) {
      layer->setVisible(visible);
    }
  }

  void applyClip(const LayoutResult& result) {
    auto* layer = static_cast<tgfx::Layer*>(const_cast<void*>(rawObject()));
    if (layer == nullptr || sourceNode == nullptr) {
      return;
    }
    bool previousClipEmpty = clipEmpty;
    if (sourceNode->hasExplicitScrollRect()) {
      auto explicitRect = ToTGFX(sourceNode->scrollRect);
      if (layer->scrollRect() != explicitRect) {
        layer->setScrollRect(explicitRect);
      }
      hasDerivedClip = false;
      clipEmpty = false;
    } else {
      auto clip = ResolveLayerClip(*sourceNode, result);
      if (clip.source == LayerClipSource::Derived) {
        auto rect = ToTGFX(clip.rect);
        if (layer->scrollRect() != rect) {
          layer->setScrollRect(rect);
        }
        hasDerivedClip = true;
        clipEmpty = false;
      } else if (clip.source == LayerClipSource::DerivedEmpty) {
        if (layer->scrollRect().width() > 0 || layer->scrollRect().height() > 0) {
          layer->setScrollRect({});
        }
        hasDerivedClip = true;
        clipEmpty = true;
      } else {
        if (hasDerivedClip) {
          layer->setScrollRect({});
          hasDerivedClip = false;
        }
        clipEmpty = false;
      }
    }
    if (previousClipEmpty != clipEmpty) {
      publishVisible();
    }
  }
};

static void ApplyLayerGeometry(RuntimeTarget* target, const LayoutContext*,
                               const LayoutResult& result) {
  static_cast<LayerRuntimeTarget*>(target)->applyLayout(result);
}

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
    size_t index = 0;
    bool isX = false;
    if (ParsePointChannel(channel, index, isX)) {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }

  void setScale(float value) {
    if (value != scale) {
      scale = value;
      rebuild();
    }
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

// Runtime target for a Text's bound object (tgfx::Text, or tgfx::ShapePath for decorative text
// excluded from the PDF text layer). Text-shaping channels (text / fontFamily / fontStyle /
// fontSize / letterSpacing / fauxBold / fauxItalic) are intercepted and forwarded to the shared
// TextHolder, which records the change and reshapes once per draw. The x / y position channels
// fall through to the base writer table (WriteTextX / WriteTextY or WriteShapePathX /
// WriteShapePathY) and mutate the bound object directly, so position animation stays lightweight
// and independent of reshaping.
struct TextRuntimeTarget : RuntimeTarget {
  std::shared_ptr<TextHolder> holder = nullptr;
  Text* node = nullptr;
  std::shared_ptr<tgfx::ShapePath> shapePath = nullptr;

  static bool IsShapingChannel(const std::string& channel) {
    return channel == "text" || channel == "fontFamily" || channel == "fontStyle" ||
           channel == "fontSize" || channel == "letterSpacing" || channel == "fauxBold" ||
           channel == "fauxItalic";
  }

  bool apply(const std::string& channel, const KeyValue& value, float mix) override {
    if (holder != nullptr && (channel == "x" || channel == "y") && rawObject() == nullptr) {
      holder->applyPendingPosition(node, channel, value, mix);
      return true;
    }
    if (holder != nullptr && IsShapingChannel(channel)) {
      return holder->apply(node, channel, value, mix);
    }
    return RuntimeTarget::apply(channel, value, mix);
  }

  bool hasWriter(const std::string& channel) const override {
    if (holder != nullptr && IsShapingChannel(channel)) {
      return true;
    }
    return RuntimeTarget::hasWriter(channel);
  }

  void releaseChannel(const std::string& channel) override {
    if (holder != nullptr && node != nullptr && (channel == "x" || channel == "y")) {
      holder->clearPendingPosition(node, channel);
    }
  }

  bool read(const std::string& channel, KeyValue* out) const override {
    if (holder != nullptr && IsShapingChannel(channel)) {
      return holder->read(node, channel, out);
    }
    return RuntimeTarget::read(channel, out);
  }
};

template <typename T>
static void ApplyTextGeometry(RuntimeTarget* target, const LayoutContext* context,
                              const LayoutResult& result) {
  auto* textTarget = static_cast<TextRuntimeTarget*>(target);
  auto tgfxText = textTarget->getObject<T>();
  if (tgfxText == nullptr || textTarget->node == nullptr) {
    return;
  }
  auto pos = textTarget->node->renderPosition(context, result);
  auto current = tgfxText->position();
  tgfxText->setPosition({textTarget->visualOverrides.count("x") ? current.x : pos.x,
                         textTarget->visualOverrides.count("y") ? current.y : pos.y});
}

// Shared TextHolder threaded through convertGroup/convertVectorElement/convertText while
// converting a TextBox's children. Null for standalone Texts and plain Groups.
struct TextBoxConvertContext {
  std::shared_ptr<TextHolder> holder = nullptr;
};

// Decode a data URI (e.g., "data:image/png;base64,...") to an Image.
static std::shared_ptr<tgfx::Image> ImageFromDataURI(const std::string& dataURI) {
  auto data = DecodeBase64DataURI(dataURI);
  if (!data) {
    return nullptr;
  }
  return tgfx::Image::MakeFromEncoded(ToTGFXData(data));
}

struct TextPathRuntimeTarget : RuntimeTarget {
  float lastScale = NAN;
  tgfx::Point lastPosition = {};
};

static tgfx::Path BuildScaledPath(const PathData* pathData, float scale) {
  auto path = ToTGFX(*pathData);
  if (scale != 1.0f) {
    path.transform(tgfx::Matrix::MakeScale(scale));
  }
  return path;
}

template <typename NodeT, typename TGFXT>
static void ApplyBoxGeometry(RuntimeTarget* target, const LayoutResult& result) {
  auto* node = static_cast<const NodeT*>(target->layoutNode);
  auto object = target->getObject<TGFXT>();
  if (node == nullptr || object == nullptr) {
    return;
  }
  auto pos = ToTGFX(node->renderPosition(result));
  auto size = node->renderSize(result);
  auto curPos = object->position();
  auto curSize = object->size();
  float px = target->visualOverrides.count("position.x") ? curPos.x : pos.x;
  float py = target->visualOverrides.count("position.y") ? curPos.y : pos.y;
  float sw = target->visualOverrides.count("size.width") ? curSize.width : size.width;
  float sh = target->visualOverrides.count("size.height") ? curSize.height : size.height;
  if (px != curPos.x || py != curPos.y) {
    object->setPosition({px, py});
  }
  if (sw != curSize.width || sh != curSize.height) {
    object->setSize({sw, sh});
  }
}

static void ApplyRectangleGeometry(RuntimeTarget* target, const LayoutContext*,
                                   const LayoutResult& result) {
  ApplyBoxGeometry<Rectangle, tgfx::Rectangle>(target, result);
}

static void ApplyEllipseGeometry(RuntimeTarget* target, const LayoutContext*,
                                 const LayoutResult& result) {
  ApplyBoxGeometry<Ellipse, tgfx::Ellipse>(target, result);
}

static void ApplyPolystarGeometry(RuntimeTarget* target, const LayoutContext*,
                                  const LayoutResult& result) {
  auto* node = static_cast<const Polystar*>(target->layoutNode);
  auto object = target->getObject<tgfx::Polystar>();
  if (node == nullptr || object == nullptr) {
    return;
  }
  auto pos = ToTGFX(node->renderPosition(result));
  auto curPos = object->position();
  float px = target->visualOverrides.count("position.x") ? curPos.x : pos.x;
  float py = target->visualOverrides.count("position.y") ? curPos.y : pos.y;
  if (px != curPos.x || py != curPos.y) {
    object->setPosition({px, py});
  }
  float outer = target->visualOverrides.count("outerRadius") ? object->outerRadius()
                                                             : node->renderOuterRadius(result);
  float inner = target->visualOverrides.count("innerRadius") ? object->innerRadius()
                                                             : node->renderInnerRadius(result);
  if (outer != object->outerRadius()) {
    object->setOuterRadius(outer);
  }
  if (inner != object->innerRadius()) {
    object->setInnerRadius(inner);
  }
}

static void ApplyPathGeometry(RuntimeTarget* target, const LayoutContext*,
                              const LayoutResult& result) {
  auto* node = static_cast<const Path*>(target->layoutNode);
  auto* pathTarget = static_cast<PathRuntimeTarget*>(target);
  if (node == nullptr || pathTarget->shapePath == nullptr) {
    return;
  }
  auto pos = ToTGFX(node->renderPosition(result));
  auto curPos = pathTarget->shapePath->position();
  float px = target->visualOverrides.count("position.x") ? curPos.x : pos.x;
  float py = target->visualOverrides.count("position.y") ? curPos.y : pos.y;
  if (px != curPos.x || py != curPos.y) {
    pathTarget->shapePath->setPosition({px, py});
  }
  pathTarget->setScale(node->renderScale(result));
}

static void ApplyGroupGeometry(RuntimeTarget* target, const LayoutContext*,
                               const LayoutResult& result) {
  auto* node = static_cast<const Group*>(target->layoutNode);
  auto group = target->getObject<tgfx::VectorGroup>();
  if (node == nullptr || group == nullptr) {
    return;
  }
  auto pos = ToTGFX(node->renderPosition(result));
  auto cur = group->position();
  float px = target->visualOverrides.count("position.x") ? cur.x : pos.x;
  float py = target->visualOverrides.count("position.y") ? cur.y : pos.y;
  if (px != cur.x || py != cur.y) {
    group->setPosition({px, py});
  }
}

static void ApplyTextPathGeometry(RuntimeTarget* target, const LayoutContext*,
                                  const LayoutResult& result) {
  auto* node = static_cast<const TextPath*>(target->layoutNode);
  auto* pathTarget = static_cast<TextPathRuntimeTarget*>(target);
  auto object = target->getObject<tgfx::TextPath>();
  if (node == nullptr || object == nullptr) {
    return;
  }
  float scale = node->renderScale(result);
  auto pos = node->renderPosition(result);
  if (scale == pathTarget->lastScale && pos.x == pathTarget->lastPosition.x &&
      pos.y == pathTarget->lastPosition.y) {
    return;
  }
  pathTarget->lastScale = scale;
  pathTarget->lastPosition = {pos.x, pos.y};
  if (node->path != nullptr) {
    auto path = BuildScaledPath(node->path, scale);
    if (pos.x != 0 || pos.y != 0) {
      path.transform(tgfx::Matrix::MakeTrans(pos.x, pos.y));
    }
    object->setPath(std::move(path));
  }
  object->setBaselineOrigin(ToTGFX(node->renderBaselineOrigin(result)));
}

// Build context that maintains state during layer tree construction.
class LayerBuilderContext {
 public:
  explicit LayerBuilderContext(bool runtime = false) : _runtime(runtime) {
  }
  virtual ~LayerBuilderContext() = default;

  void setDocument(const PAGXDocument* document) {
    _document = document;
    _mappingTable = nullptr;
    _mappingTableBuilt = false;
  }

  GlyphRunMappingTable* GetMappingTable() {
    // Built lazily so refreshes that reuse existing TextBlobs skip the document scan.
    if (!_mappingTableBuilt) {
      _mappingTableBuilt = true;
      if (_document != nullptr) {
        _mappingTable = GlyphRunRenderer::BuildMappingTable(*_document);
      }
    }
    return _mappingTable.get();
  }

  // Builds a single Composition's subtree, exposed for PAGComposition runtime slots that need
  // their own independent layerMap. The returned LayerBuildResult.root is a fresh container layer
  // populated with the composition's child layers. Per-slot mask resolution still runs on the
  // returned tree so layer styles, filters, etc. behave the same as the document-wide build.
  LayerBuildResult buildSubtree(const Composition* comp) {
    auto root = tgfx::Layer::Make();
    if (comp != nullptr) {
      for (const auto& child : comp->layers) {
        auto childLayer = convertLayer(child);
        if (childLayer) {
          root->addChild(childLayer);
        }
      }
      resolvePendingMasks();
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
    // several tgfx Layers; we only surface the first one here to keep the public contract stable.
    // Runtime code that needs every copy uses RuntimeBinding.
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
    _result.binding.removeMaskLinksForOwner(node);
    // applyLayerAttributes only assigns the mutable attributes when they differ from the default,
    // and the mask is only re-applied when node->mask is set, so reset them first; otherwise an
    // edit that cleared a blendMode / scrollRect / style / filter / mask would keep the previously
    // built value instead of reverting to the default. The transform needs no reset because
    // initTransform below always publishes the complete matrix.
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
      VectorParentContext parent = {};
      parent.layer = std::static_pointer_cast<tgfx::VectorLayer>(layer);
      parent.elements = &contents;
      auto* previousParent = _vectorParent;
      _vectorParent = &parent;
      for (const auto& element : node->contents) {
        auto tgfxElement = convertVectorElement(element);
        if (tgfxElement) {
          contents.push_back(tgfxElement);
        }
      }
      _vectorParent = previousParent;
      vectorLayer->setContents(std::move(contents));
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
    // Re-seed the transform pose from the node's current authored values, mirroring the initial
    // build (see convertLayer). A document edit to the Layer transform must update the
    // LayerRuntimeTarget pose; otherwise a concurrent transform animation would mix against the
    // stale pose. The target installed for a Layer node is always a LayerRuntimeTarget
    // (convertLayer), so the static_cast is safe.
    auto* layerTarget = static_cast<LayerRuntimeTarget*>(_result.binding.getTarget(node));
    if (layerTarget != nullptr) {
      layerTarget->initTransform(node, static_cast<const LayoutResult&>(*node));
    }
    if (node->mask != nullptr) {
      _pendingMasks.emplace_back(layer, node, node->mask, ToTGFXMaskType(node->maskType));
      resolvePendingMasks();
    }
    // Reconcile nested child layers (Layer.children) so additions and removals are reflected.
    // Composition slot layers are skipped: their children come from the runtime composition slot,
    // not from convertLayer's child recursion.
    if (node->composition == nullptr) {
      reconcileChildLayers(node, layer.get());
    }
    _result.binding.syncMaskVisibility();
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
    // since removeFromParent mutates the parent's child list.
    auto tgfxChildren = parentLayer->children();
    for (const auto& tgfxChild : tgfxChildren) {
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
    *binding = std::move(_result.binding);
    return layer;
  }

  std::shared_ptr<tgfx::Layer> build(const PAGXDocument& document) {
    setDocument(&document);
    // Build layer tree.
    auto rootLayer = tgfx::Layer::Make();
    // Apply canvas clipping: the root layer clips to the canvas dimensions.
    rootLayer->setScrollRect(tgfx::Rect::MakeWH(document.width, document.height));
    for (const auto& layer : document.layers) {
      auto childLayer = convertLayer(layer);
      if (childLayer) {
        rootLayer->addChild(childLayer);
      }
    }
    resolvePendingMasks();
    return rootLayer;
  }

  void resolvePendingMasks() {
    for (const auto& [layer, ownerNode, maskPagx, maskType] : _pendingMasks) {
      auto it = _tgfxLayersByPagxLayer.find(maskPagx);
      if (it != _tgfxLayersByPagxLayer.end() && !it->second.empty()) {
        auto maskLayer = it->second.front();
        layer->setMask(maskLayer);
        layer->setMaskType(maskType);
        _result.binding.addMaskLink(ownerNode, maskPagx, maskType);
      }
    }
    _pendingMasks.clear();
    _result.binding.syncMaskVisibility();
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
      // Install a transform-aware target so the Layer's transform channels share one pose. set()
      // preserves any existing object, so install before set().
      auto target = std::unique_ptr<RuntimeTarget>(new LayerRuntimeTarget());
      auto* layerTarget =
          static_cast<LayerRuntimeTarget*>(_result.binding.setTarget(node, std::move(target)));
      _result.binding.bindLayoutGeometry(node, node, ApplyLayerGeometry);
      // Register the layer for mask lookups and the 1:1 layerMap result. A single pagx Layer may
      // appear here multiple times when its owning Composition is instanced more than once, so we
      // append rather than overwrite.
      _tgfxLayersByPagxLayer[node].push_back(layer);
      _result.binding.set(node, layer);
      bindLayerChannels(node);

      applyLayerAttributes(node, layer.get());
      // Seed the transform pose from the authored values and compose it into the layer, so the
      // first animated frame mixes against the static transform.
      if (layerTarget != nullptr) {
        layerTarget->initTransform(node, static_cast<const LayoutResult&>(*node));
      }

      // Queue mask to be applied in second pass.
      if (node->mask != nullptr) {
        _pendingMasks.emplace_back(layer, node, node->mask, ToTGFXMaskType(node->maskType));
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

  // The transform channels are handled by LayerRuntimeTarget::apply (they share one pose), so they
  // are not registered as plain writers here.
  void bindLayerChannels(const Layer* node) {
    _result.binding.setAccessor(
        node, "alpha", WriteMixedAlpha<tgfx::Layer, &tgfx::Layer::alpha, &tgfx::Layer::setAlpha>,
        ReadScalar<tgfx::Layer, &tgfx::Layer::alpha>);
    _result.binding.setAccessor(node, "visible", WriteLayerVisible,
                                ReadBoolean<tgfx::Layer, &tgfx::Layer::visible>);
    _result.binding.setAccessor(node, "blendMode", WriteLayerBlendMode, ReadLayerBlendMode);
    _result.binding.setAccessor(node, "name", WriteLayerName, ReadLayerName);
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
      auto childLayer = convertLayer(compLayer);
      if (childLayer) {
        containerLayer->addChild(childLayer);
      }
    }
    return containerLayer;
  }

  std::shared_ptr<tgfx::Layer> convertVectorLayer(const Layer* node) {
    auto layer = tgfx::VectorLayer::Make();
    std::vector<std::shared_ptr<tgfx::VectorElement>> contents = {};
    contents.reserve(node->contents.size());
    VectorParentContext parent = {};
    parent.layer = layer;
    parent.elements = &contents;
    auto* previousParent = _vectorParent;
    _vectorParent = &parent;
    for (const auto& element : node->contents) {
      auto tgfxElement = convertVectorElement(element);
      if (tgfxElement) {
        contents.push_back(tgfxElement);
      }
    }
    _vectorParent = previousParent;
    layer->setContents(std::move(contents));
    return layer;
  }

  // Generate TextBlob for a Text node using GlyphRunRenderer with the given inverse matrix.
  // For standalone Text (not inside TextBox), inverseMatrix is Identity.
  // For TextBox children, inverseMatrix cancels the cumulative Group transforms.
  void PrepareTextBlob(const Text* text, const tgfx::Matrix& inverseMatrix,
                       std::shared_ptr<tgfx::TextBlob>& outBlob,
                       std::vector<tgfx::Point>& outAnchors) {
    if (text == nullptr || text->glyphData == nullptr) {
      return;
    }
    if (!text->glyphData->layoutRuns.empty()) {
      auto built = GlyphRunRenderer::BuildTextBlobForText(
          text, text->glyphData->layoutRuns, text->text, inverseMatrix, false);
      outBlob = built.blob;
      outAnchors = built.anchors;
    } else if (!text->glyphRuns.empty()) {
      GlyphRunRenderer::BuildTextBlob(text, inverseMatrix, outBlob, outAnchors, GetMappingTable());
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

  // Mixes a string vector item by item (count plus each item's length and bytes); hashing the
  // vector buffer directly would depend on std::string object layout.
  static void FnvMixStringVector(uint64_t* h, const std::vector<std::string>& vec) {
    size_t count = vec.size();
    FnvMix(h, &count, sizeof(count));
    for (const auto& item : vec) {
      size_t length = item.size();
      FnvMix(h, &length, sizeof(length));
      if (length > 0) {
        FnvMix(h, item.data(), length);
      }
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
    // 4. Per-run geometry and in-memory cluster/Unicode metadata. Fields not serialized to XML
    // default to empty or false, so identical legacy runs still produce matching fingerprints.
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
      FnvMixVector(&h, run->clusterText);
      FnvMixVector(&h, run->clusterOffsets);
      FnvMixStringVector(&h, run->glyphUnicodeSequences);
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

  // Runtime builds keep the result in _preparedTextBlobs. Static builds also publish the
  // prepared blob and anchors on the source Text for export.
  void prepareTextBlobCached(const Text* text, const tgfx::Matrix& inverseMatrix) {
    if (text == nullptr || text->glyphData == nullptr) return;
    if (_preparedTextBlobs.find(text) != _preparedTextBlobs.end()) return;
    PreparedTextBlob prepared = {};
    // The runtime-shaping path uses layoutRuns rather than glyphRuns; the fingerprint scheme
    // here covers only the embedded glyphRuns path, which is what cocraft exports. Fall back
    // to the uncached path for layoutRuns to stay correct.
    if (!text->glyphData->layoutRuns.empty() || text->glyphRuns.empty()) {
      PrepareTextBlob(text, inverseMatrix, prepared.textBlob, prepared.anchors);
    } else {
      auto fingerprint = ComputeTextBlobFingerprint(text, inverseMatrix);
      size_t glyphSum = SumGlyphCount(text);
      auto it = _textBlobCache.find(fingerprint);
      if (it != _textBlobCache.end() && it->second.glyphSum == glyphSum) {
        prepared.textBlob = it->second.textBlob;
        prepared.anchors = it->second.anchors;
      } else {
        PrepareTextBlob(text, inverseMatrix, prepared.textBlob, prepared.anchors);
        if (prepared.textBlob != nullptr) {
          _textBlobCache[fingerprint] =
              TextBlobCacheEntry{glyphSum, prepared.textBlob, prepared.anchors};
        }
      }
    }
    if (!_runtime) {
      text->glyphData->textBlob = prepared.textBlob;
      text->glyphData->anchors = prepared.anchors;
    }
    _preparedTextBlobs[text] = std::move(prepared);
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

  // NaN falls back to the in-range value closest to zero; infinities saturate to the nearest bound.
  static float ClampRange(float value, float minValue, float maxValue) {
    if (std::isnan(value)) {
      return std::clamp(0.0f, minValue, maxValue);
    }
    return std::clamp(value, minValue, maxValue);
  }

  static float ClampUnit(float value) {
    return ClampRange(value, 0.0f, 1.0f);
  }

  static float ClampNonNegative(float value) {
    if (!std::isfinite(value)) {
      return 0.0f;
    }
    return std::max(0.0f, value);
  }

  // Non-finite or non-positive values fall back to a small positive floor: tgfx noise sizes ignore
  // writes <= 0 (keeping the previous size), and NaN must not reach the shader.
  static float ClampPositive(float value) {
    if (!std::isfinite(value) || value <= 0.0f) {
      return 1.0e-4f;
    }
    return value;
  }

  static float ClampPercent(float value) {
    return ClampRange(value, 0.0f, 100.0f);
  }

  static float ClampDepth(float value) {
    return ClampRange(value, 1.0f, 100.0f);
  }

  static float ClampLightAngle(float value) {
    return ClampRange(value, -179.0f, 180.0f);
  }

  // Maps NaN to 0 (clear), -inf to -1 (no-op), and saturates positive copies at
  // MAX_REPEATER_COPIES so tgfx never converts an unbounded value to int.
  static float ClampRepeaterCopies(float value) {
    if (std::isnan(value)) {
      return 0.0f;
    }
    if (std::isinf(value) && value < 0.0f) {
      return -1.0f;
    }
    return std::min(value, detail::MAX_REPEATER_COPIES);
  }

  // Non-positive counts produce an empty path; NaN and -inf also map to 0 so tgfx never converts a
  // non-finite or unbounded float count to int.
  static float ClampPolystarPointCount(float value) {
    if (std::isnan(value) || value <= 0.0f) {
      return 0.0f;
    }
    return std::min(value, detail::MAX_POLYSTAR_POINT_COUNT);
  }

  static tgfx::Color ClampTGFXColor(const tgfx::Color& color) {
    tgfx::Color result = color;
    result.red = ClampUnit(result.red);
    result.green = ClampUnit(result.green);
    result.blue = ClampUnit(result.blue);
    result.alpha = ClampUnit(result.alpha);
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

  // Templated writers for float channels bounded to [0, 1], [0, infinity), or strictly positive.
  // Clamping runs after mixing so blends and easing overshoot stay in the renderable domain.
  template <typename T, auto Getter, auto Setter>
  static void WriteMixedAlpha(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(ClampUnit(MixFloat((obj->*Getter)(), *v, mix)));
  }

  template <typename T, auto Getter, auto Setter>
  static void WriteMixedNonNegative(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(ClampNonNegative(MixFloat((obj->*Getter)(), *v, mix)));
  }

  template <typename T, auto Getter, auto Setter>
  static void WriteMixedPositive(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(ClampPositive(MixFloat((obj->*Getter)(), *v, mix)));
  }

  // Templated writer for float channels whose renderable domain is bounded by a clamp function.
  template <typename T, auto Getter, auto Setter, float (*Clamp)(float)>
  static void WriteMixedClamped(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(Clamp(MixFloat((obj->*Getter)(), *v, mix)));
  }

  // Templated writer for tgfx Color channels (setter takes const Color&).
  template <typename T, auto Getter, auto Setter>
  static void WriteMixedColor(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* obj = static_cast<T*>(object);
    (obj->*Setter)(ClampTGFXColor(MixTGFXColor((obj->*Getter)(), ToTGFX(*v), mix)));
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
      size.width = ClampNonNegative(MixFloat(size.width, *v, mix));
    } else {
      size.height = ClampNonNegative(MixFloat(size.height, *v, mix));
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
    rect->setRoundness(ClampNonNegative(MixFloat(current, *v, mix)));
  }

  static bool ReadRectangleRoundness(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::Rectangle*>(object)->roundness()[0]};
    return true;
  }

  std::shared_ptr<tgfx::Rectangle> convertRectangle(const Rectangle* node) {
    auto rect = tgfx::Rectangle::Make();
    rect->setRoundness(node->roundness);
    rect->setReversed(node->reversed);
    _result.binding.set(node, rect);
    _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyRectangleGeometry,
                                               static_cast<const LayoutResult&>(*node));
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
    ellipse->setReversed(node->reversed);
    _result.binding.set(node, ellipse);
    _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyEllipseGeometry,
                                               static_cast<const LayoutResult&>(*node));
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
    polystar->setPointCount(ClampPolystarPointCount(node->pointCount));
    polystar->setOuterRoundness(ClampUnit(node->outerRoundness));
    polystar->setInnerRoundness(ClampUnit(node->innerRoundness));
    polystar->setRotation(node->rotation);
    polystar->setReversed(node->reversed);
    if (node->type == PolystarType::Polygon) {
      polystar->setPolystarType(tgfx::PolystarType::Polygon);
    } else {
      polystar->setPolystarType(tgfx::PolystarType::Star);
    }
    _result.binding.set(node, polystar);
    _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyPolystarGeometry,
                                               static_cast<const LayoutResult&>(*node));
    _result.binding.setAccessor(
        node, "pointCount",
        WriteMixedClamped<tgfx::Polystar, &tgfx::Polystar::pointCount,
                          &tgfx::Polystar::setPointCount, &ClampPolystarPointCount>,
        ReadScalar<tgfx::Polystar, &tgfx::Polystar::pointCount>);
    _result.binding.setAccessor(node, "outerRadius",
                                WriteMixedNonNegative<tgfx::Polystar, &tgfx::Polystar::outerRadius,
                                                      &tgfx::Polystar::setOuterRadius>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::outerRadius>);
    _result.binding.setAccessor(node, "innerRadius",
                                WriteMixedNonNegative<tgfx::Polystar, &tgfx::Polystar::innerRadius,
                                                      &tgfx::Polystar::setInnerRadius>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::innerRadius>);
    _result.binding.setAccessor(node, "outerRoundness",
                                WriteMixedClamped<tgfx::Polystar, &tgfx::Polystar::outerRoundness,
                                                  &tgfx::Polystar::setOuterRoundness, &ClampUnit>,
                                ReadScalar<tgfx::Polystar, &tgfx::Polystar::outerRoundness>);
    _result.binding.setAccessor(node, "innerRoundness",
                                WriteMixedClamped<tgfx::Polystar, &tgfx::Polystar::innerRoundness,
                                                  &tgfx::Polystar::setInnerRoundness, &ClampUnit>,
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
    auto path = BuildScaledPath(pathData, scale);
    _scaledPathCache[key] = path;
    return path;
  }

  std::shared_ptr<tgfx::ShapePath> convertPath(const Path* node) {
    auto shapePath = tgfx::ShapePath::Make();
    float initialScale = node->renderScale(static_cast<const LayoutResult&>(*node));
    if (node->data != nullptr) {
      shapePath->setPath(getScaledPath(node->data, initialScale));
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
      target->scale = initialScale;
      _result.binding.setTarget(node, std::move(target));
      _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyPathGeometry,
                                                 static_cast<const LayoutResult&>(*node));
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

  static void WriteShapePathX(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* shapePath = static_cast<tgfx::ShapePath*>(object);
    auto pos = shapePath->position();
    pos.x = MixFloat(pos.x, *v, mix);
    shapePath->setPosition(pos);
  }

  static void WriteShapePathY(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* shapePath = static_cast<tgfx::ShapePath*>(object);
    auto pos = shapePath->position();
    pos.y = MixFloat(pos.y, *v, mix);
    shapePath->setPosition(pos);
  }

  static bool ReadShapePathX(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::ShapePath*>(object)->position().x};
    return true;
  }

  static bool ReadShapePathY(const void* object, KeyValue* out) {
    *out = KeyValue{static_cast<const tgfx::ShapePath*>(object)->position().y};
    return true;
  }

  std::shared_ptr<tgfx::VectorElement> convertText(Text* node) {
    prepareTextBlobCached(node, tgfx::Matrix::I());
    auto prepared = _preparedTextBlobs.find(node);
    auto textBlob = prepared != _preparedTextBlobs.end() ? prepared->second.textBlob : nullptr;
    // Install a TextRuntimeTarget so ViewModel/Animation writes to the text-shaping channels are
    // routed to a TextHolder (deferred reshape), while x / y keep the direct position writers.
    auto* target = static_cast<TextRuntimeTarget*>(
        _result.binding.setTarget(node, std::unique_ptr<RuntimeTarget>(new TextRuntimeTarget())));
    target->node = node;
    target->textShapingTarget = true;
    if (!node->emitPdfText) {
      // Decorative text renders as a ShapePath so it stays out of the PDF text layer, but still
      // installs a TextRuntimeTarget so runtime text-shaping edits rebuild its path through the
      // TextHolder.
      auto shapePath = tgfx::ShapePath::Make();
      shapePath->setPosition(ToTGFX(node->renderPosition()));
      if (textBlob != nullptr) {
        auto shape = tgfx::Shape::MakeFrom(textBlob);
        if (shape != nullptr) {
          shapePath->setPath(shape->getPath());
        }
      }
      target->setObject(shapePath);
      target->shapePath = shapePath;
      target->setWriter("x", WriteShapePathX);
      target->setReader("x", ReadShapePathX);
      target->setWriter("y", WriteShapePathY);
      target->setReader("y", ReadShapePathY);
      _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyTextGeometry<tgfx::ShapePath>,
                                                 static_cast<const LayoutResult&>(*node));
      wireTextRuntime(node, target);
      return shapePath;
    }
    auto tgfxText =
        textBlob != nullptr ? tgfx::Text::Make(textBlob, prepared->second.anchors) : nullptr;
    if (tgfxText != nullptr) {
      auto pos = node->renderPosition();
      tgfxText->setPosition(tgfx::Point::Make(pos.x, pos.y));
    }
    // An initially empty Text keeps its target and holder so glyphs appearing later can restore
    // the tgfx::Text at its original position in the parent group.
    target->setObject(tgfxText);
    target->setWriter("x", WriteTextX);
    target->setReader("x", ReadTextX);
    target->setWriter("y", WriteTextY);
    target->setReader("y", ReadTextY);
    if (tgfxText != nullptr) {
      _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyTextGeometry<tgfx::Text>,
                                                 static_cast<const LayoutResult&>(*node));
    } else {
      _result.binding.bindLayoutGeometry(node, node, ApplyTextGeometry<tgfx::Text>);
    }
    wireTextRuntime(node, target);
    return tgfxText;
  }

  // Hook for wiring the runtime text-reshaping mechanism (TextHolder) onto a freshly built
  // tgfx::Text or ShapePath. The static build does nothing: it carries no ViewModel/Animation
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
      _result.binding.setAccessor(
          node, "alpha",
          WriteMixedAlpha<tgfx::FillStyle, &tgfx::FillStyle::alpha, &tgfx::FillStyle::setAlpha>,
          ReadScalar<tgfx::FillStyle, &tgfx::FillStyle::alpha>);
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
    _result.binding.setAccessor(
        node, "width",
        WriteMixedNonNegative<tgfx::StrokeStyle, &tgfx::StrokeStyle::strokeWidth,
                              &tgfx::StrokeStyle::setStrokeWidth>,
        ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::strokeWidth>);
    _result.binding.setAccessor(
        node, "alpha",
        WriteMixedAlpha<tgfx::StrokeStyle, &tgfx::StrokeStyle::alpha, &tgfx::StrokeStyle::setAlpha>,
        ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::alpha>);
    _result.binding.setAccessor(
        node, "miterLimit",
        WriteMixedNonNegative<tgfx::StrokeStyle, &tgfx::StrokeStyle::miterLimit,
                              &tgfx::StrokeStyle::setMiterLimit>,
        ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::miterLimit>);
    _result.binding.setAccessor(node, "dashOffset",
                                WriteMixedFloat<tgfx::StrokeStyle, &tgfx::StrokeStyle::dashOffset,
                                                &tgfx::StrokeStyle::setDashOffset>,
                                ReadScalar<tgfx::StrokeStyle, &tgfx::StrokeStyle::dashOffset>);

    return stroke;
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
    WriteMixedColor<tgfx::SolidColor, &tgfx::SolidColor::color, &tgfx::SolidColor::setColor>(
        solid, value, mix);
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
          _result.binding.setAccessor(solid, "color",
                                      WriteMixedColor<tgfx::SolidColor, &tgfx::SolidColor::color,
                                                      &tgfx::SolidColor::setColor>,
                                      ReadSolidColor);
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
    colors[stop->index] = ClampTGFXColor(MixTGFXColor(colors[stop->index], target, mix));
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
          WriteMixedNonNegative<tgfx::RadialGradient, &tgfx::RadialGradient::radius,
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
          WriteMixedNonNegative<tgfx::DiamondGradient, &tgfx::DiamondGradient::radius,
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
      if (!node->matrix.isIdentity()) {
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
      } else if (IsDataUri(imageNode->filePath)) {
        image = ImageFromDataURI(imageNode->filePath);
      } else if (!imageNode->filePath.empty()) {
        image = tgfx::Image::MakeFromFile(imageNode->filePath);
      }
    }
    if (image && !image->isTextureBacked()) {
      // A null result means the image cannot provide a mip chain (for example a rasterized image
      // whose source is a host texture). Keep the unmipmapped image instead of dropping the whole
      // fill, which is what assigning the null back would do.
      auto mipmapped = image->makeMipmapped(true);
      if (mipmapped != nullptr) {
        image = mipmapped;
      }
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
    textPath->setBaselineAngle(node->baselineAngle);
    textPath->setFirstMargin(node->firstMargin);
    textPath->setLastMargin(node->lastMargin);
    textPath->setPerpendicular(node->perpendicular);
    textPath->setReversed(node->reversed);
    textPath->setForceAlignment(node->forceAlignment);
    _result.binding.setTarget(node, std::unique_ptr<RuntimeTarget>(new TextPathRuntimeTarget()));
    _result.binding.set(node, textPath);
    _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyTextPathGeometry,
                                               static_cast<const LayoutResult&>(*node));
    return textPath;
  }

  std::shared_ptr<tgfx::RoundCorner> convertRoundCorner(const RoundCorner* node) {
    auto round = tgfx::RoundCorner::Make();
    round->setRadius(node->radius);
    _result.binding.set(node, round);
    _result.binding.setAccessor(node, "radius",
                                WriteMixedNonNegative<tgfx::RoundCorner, &tgfx::RoundCorner::radius,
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
    repeater->setCopies(ClampRepeaterCopies(node->copies));
    repeater->setOffset(node->offset);
    repeater->setOrder(ToTGFX(node->order));
    repeater->setAnchor(ToTGFX(node->anchor));
    repeater->setPosition(ToTGFX(node->position));
    repeater->setRotation(node->rotation);
    repeater->setScale(ToTGFX(node->scale));
    repeater->setStartAlpha(node->startAlpha);
    repeater->setEndAlpha(node->endAlpha);
    _result.binding.set(node, repeater);
    _result.binding.setAccessor(node, "copies",
                                WriteMixedClamped<tgfx::Repeater, &tgfx::Repeater::copies,
                                                  &tgfx::Repeater::setCopies, &ClampRepeaterCopies>,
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
                                WriteMixedAlpha<tgfx::Repeater, &tgfx::Repeater::startAlpha,
                                                &tgfx::Repeater::setStartAlpha>,
                                ReadScalar<tgfx::Repeater, &tgfx::Repeater::startAlpha>);
    _result.binding.setAccessor(
        node, "endAlpha",
        WriteMixedAlpha<tgfx::Repeater, &tgfx::Repeater::endAlpha, &tgfx::Repeater::setEndAlpha>,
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
    modifier->setFillColor(current.has_value() ? ClampTGFXColor(MixTGFXColor(*current, target, mix))
                                               : ClampTGFXColor(target));
  }

  static void WriteTextModifierStrokeColor(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<Color>(&value);
    if (v == nullptr) {
      return;
    }
    auto* modifier = static_cast<tgfx::TextModifier*>(object);
    auto target = ToTGFX(*v);
    auto current = modifier->strokeColor();
    modifier->setStrokeColor(current.has_value()
                                 ? ClampTGFXColor(MixTGFXColor(*current, target, mix))
                                 : ClampTGFXColor(target));
  }

  static void WriteTextModifierStrokeWidth(void* object, const KeyValue& value, float mix) {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* modifier = static_cast<tgfx::TextModifier*>(object);
    auto current = modifier->strokeWidth();
    auto mixed = current.has_value() ? MixFloat(*current, *v, mix) : *v;
    modifier->setStrokeWidth(ClampNonNegative(mixed));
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
    _result.binding.setAccessor(node, "alpha",
                                WriteMixedAlpha<tgfx::TextModifier, &tgfx::TextModifier::alpha,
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
  virtual std::shared_ptr<tgfx::VectorGroup> convertTextBox(const TextBox* node) {
    return convertGroup(node);
  }

  std::shared_ptr<tgfx::VectorGroup> convertGroup(const Group* node) {
    auto group = tgfx::VectorGroup::Make();
    std::vector<std::shared_ptr<tgfx::VectorElement>> elements;
    elements.reserve(node->elements.size());
    VectorParentContext parent = {};
    parent.group = group;
    parent.elements = &elements;
    auto* previousParent = _vectorParent;
    _vectorParent = &parent;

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
    _vectorParent = previousParent;

    // Apply transform properties
    if (node->anchor.x != 0 || node->anchor.y != 0) {
      group->setAnchor(ToTGFX(node->anchor));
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
    _result.binding.bindAndApplyLayoutGeometry(node, node, ApplyGroupGeometry,
                                               static_cast<const LayoutResult&>(*node));
    _result.binding.setAccessor(node, "rotation",
                                WriteMixedFloat<tgfx::VectorGroup, &tgfx::VectorGroup::rotation,
                                                &tgfx::VectorGroup::setRotation>,
                                ReadScalar<tgfx::VectorGroup, &tgfx::VectorGroup::rotation>);
    _result.binding.setAccessor(
        node, "alpha",
        WriteMixedAlpha<tgfx::VectorGroup, &tgfx::VectorGroup::alpha, &tgfx::VectorGroup::setAlpha>,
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
    layer->setVisible(node->visible);
    layer->setAlpha(node->alpha);
    if (node->blendMode != BlendMode::Normal) {
      layer->setBlendMode(ToTGFX(node->blendMode));
    }

    // The transform is composed by LayerRuntimeTarget::initTransform.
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
        // Drift guard: only GlassStyle opts into the layer's own geometry in tgfx, and the
        // optimizer / verify predicates (UsesOwnGeometryMask) rely on that one-to-one mapping.
        DEBUG_ASSERT((tgfxStyle->contentSource() == tgfx::LayerStyleContentSource::Geometry) ==
                     (style->nodeType() == NodeType::GlassStyle));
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
    for (const auto& filter : node->filters) {
      auto tgfxFilter = convertLayerFilter(filter);
      if (tgfxFilter) {
        filters.push_back(tgfxFilter);
      }
    }
    if (!filters.empty()) {
      layer->setFilters(filters);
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
        auto tgfxStyle =
            tgfx::DropShadowStyle::Make(style->offsetX, style->offsetY, style->blurX, style->blurY,
                                        ToTGFX(style->color), style->showBehindLayer);
        if (node->blendMode != BlendMode::Normal) {
          tgfxStyle->setBlendMode(ToTGFX(node->blendMode));
        }
        tgfxStyle->setSpread(style->spread);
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
        tgfxStyle->setSpread(style->spread);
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
        auto tgfxStyle = tgfx::GlassStyle::Make(
            ClampPercent(style->refraction), ClampDepth(style->depth), ClampPercent(style->frost),
            ClampPercent(style->dispersion), ClampPercent(style->splay),
            ClampLightAngle(style->lightAngle), ClampPercent(style->lightIntensity));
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

  static void WriteDropShadowStyleShowBehindLayer(void* object, const KeyValue& value, float) {
    auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return;
    }
    static_cast<tgfx::DropShadowStyle*>(object)->setShowBehindLayer(*v);
  }

  void bindDropShadowStyleChannels(const DropShadowStyle* node) {
    _result.binding.setAccessor(
        node, "offsetX",
        WriteMixedFloat<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::offsetX,
                        &tgfx::DropShadowStyle::setOffsetX>,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY",
        WriteMixedFloat<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::offsetY,
                        &tgfx::DropShadowStyle::setOffsetY>,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::offsetY>);
    _result.binding.setAccessor(
        node, "blurX",
        WriteMixedNonNegative<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::blurrinessX,
                              &tgfx::DropShadowStyle::setBlurrinessX>,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY",
        WriteMixedNonNegative<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::blurrinessY,
                              &tgfx::DropShadowStyle::setBlurrinessY>,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::blurrinessY>);
    _result.binding.setAccessor(
        node, "spread",
        WriteMixedFloat<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::spread,
                        &tgfx::DropShadowStyle::setSpread>,
        ReadScalar<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::spread>);
    _result.binding.setAccessor(
        node, "color",
        WriteMixedColor<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::color,
                        &tgfx::DropShadowStyle::setColor>,
        ReadColorChannel<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::color>);
    _result.binding.setAccessor(
        node, "showBehindLayer", WriteDropShadowStyleShowBehindLayer,
        ReadBoolean<tgfx::DropShadowStyle, &tgfx::DropShadowStyle::showBehindLayer>);
  }

  void bindInnerShadowStyleChannels(const InnerShadowStyle* node) {
    _result.binding.setAccessor(
        node, "offsetX",
        WriteMixedFloat<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::offsetX,
                        &tgfx::InnerShadowStyle::setOffsetX>,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY",
        WriteMixedFloat<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::offsetY,
                        &tgfx::InnerShadowStyle::setOffsetY>,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::offsetY>);
    _result.binding.setAccessor(
        node, "blurX",
        WriteMixedNonNegative<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::blurrinessX,
                              &tgfx::InnerShadowStyle::setBlurrinessX>,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY",
        WriteMixedNonNegative<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::blurrinessY,
                              &tgfx::InnerShadowStyle::setBlurrinessY>,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::blurrinessY>);
    _result.binding.setAccessor(
        node, "spread",
        WriteMixedFloat<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::spread,
                        &tgfx::InnerShadowStyle::setSpread>,
        ReadScalar<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::spread>);
    _result.binding.setAccessor(
        node, "color",
        WriteMixedColor<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::color,
                        &tgfx::InnerShadowStyle::setColor>,
        ReadColorChannel<tgfx::InnerShadowStyle, &tgfx::InnerShadowStyle::color>);
  }

  void bindBackgroundBlurStyleChannels(const BackgroundBlurStyle* node) {
    _result.binding.setAccessor(
        node, "blurX",
        WriteMixedNonNegative<tgfx::BackgroundBlurStyle, &tgfx::BackgroundBlurStyle::blurrinessX,
                              &tgfx::BackgroundBlurStyle::setBlurrinessX>,
        ReadScalar<tgfx::BackgroundBlurStyle, &tgfx::BackgroundBlurStyle::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY",
        WriteMixedNonNegative<tgfx::BackgroundBlurStyle, &tgfx::BackgroundBlurStyle::blurrinessY,
                              &tgfx::BackgroundBlurStyle::setBlurrinessY>,
        ReadScalar<tgfx::BackgroundBlurStyle, &tgfx::BackgroundBlurStyle::blurrinessY>);
  }

  void bindGlassStyleChannels(const pagx::GlassStyle* node) {
    _result.binding.setAccessor(node, "refraction",
                                WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::refraction,
                                                  &tgfx::GlassStyle::setRefraction, &ClampPercent>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::refraction>);
    _result.binding.setAccessor(node, "depth",
                                WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::depth,
                                                  &tgfx::GlassStyle::setDepth, &ClampDepth>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::depth>);
    _result.binding.setAccessor(node, "frost",
                                WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::frost,
                                                  &tgfx::GlassStyle::setFrost, &ClampPercent>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::frost>);
    _result.binding.setAccessor(node, "dispersion",
                                WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::dispersion,
                                                  &tgfx::GlassStyle::setDispersion, &ClampPercent>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::dispersion>);
    _result.binding.setAccessor(node, "splay",
                                WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::splay,
                                                  &tgfx::GlassStyle::setSplay, &ClampPercent>,
                                ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::splay>);
    _result.binding.setAccessor(
        node, "lightAngle",
        WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::lightAngle,
                          &tgfx::GlassStyle::setLightAngle, &ClampLightAngle>,
        ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::lightAngle>);
    _result.binding.setAccessor(
        node, "lightIntensity",
        WriteMixedClamped<tgfx::GlassStyle, &tgfx::GlassStyle::lightIntensity,
                          &tgfx::GlassStyle::setLightIntensity, &ClampPercent>,
        ReadScalar<tgfx::GlassStyle, &tgfx::GlassStyle::lightIntensity>);
  }

  void bindNoiseStyleChannels(const pagx::NoiseStyle* node) {
    _result.binding.setAccessor(
        node, "size",
        WriteMixedPositive<tgfx::NoiseStyle, &tgfx::NoiseStyle::size, &tgfx::NoiseStyle::setSize>,
        ReadScalar<tgfx::NoiseStyle, &tgfx::NoiseStyle::size>);
    _result.binding.setAccessor(node, "density",
                                WriteMixedAlpha<tgfx::NoiseStyle, &tgfx::NoiseStyle::density,
                                                &tgfx::NoiseStyle::setDensity>,
                                ReadScalar<tgfx::NoiseStyle, &tgfx::NoiseStyle::density>);
    _result.binding.setAccessor(
        node, "seed",
        WriteMixedFloat<tgfx::NoiseStyle, &tgfx::NoiseStyle::seed, &tgfx::NoiseStyle::setSeed>,
        ReadScalar<tgfx::NoiseStyle, &tgfx::NoiseStyle::seed>);
    switch (node->mode) {
      case NoiseMode::Mono:
        _result.binding.setAccessor(
            node, "color",
            WriteMixedColor<tgfx::MonoNoiseStyle, &tgfx::MonoNoiseStyle::color,
                            &tgfx::MonoNoiseStyle::setColor>,
            ReadColorChannel<tgfx::MonoNoiseStyle, &tgfx::MonoNoiseStyle::color>);
        break;
      case NoiseMode::Duo:
        _result.binding.setAccessor(
            node, "firstColor",
            WriteMixedColor<tgfx::DuoNoiseStyle, &tgfx::DuoNoiseStyle::firstColor,
                            &tgfx::DuoNoiseStyle::setFirstColor>,
            ReadColorChannel<tgfx::DuoNoiseStyle, &tgfx::DuoNoiseStyle::firstColor>);
        _result.binding.setAccessor(
            node, "secondColor",
            WriteMixedColor<tgfx::DuoNoiseStyle, &tgfx::DuoNoiseStyle::secondColor,
                            &tgfx::DuoNoiseStyle::setSecondColor>,
            ReadColorChannel<tgfx::DuoNoiseStyle, &tgfx::DuoNoiseStyle::secondColor>);
        break;
      case NoiseMode::Multi:
        _result.binding.setAccessor(
            node, "opacity",
            WriteMixedAlpha<tgfx::MultiNoiseStyle, &tgfx::MultiNoiseStyle::opacity,
                            &tgfx::MultiNoiseStyle::setOpacity>,
            ReadScalar<tgfx::MultiNoiseStyle, &tgfx::MultiNoiseStyle::opacity>);
        break;
    }
  }

  void bindBlurFilterChannels(const BlurFilter* node) {
    _result.binding.setAccessor(
        node, "blurX",
        WriteMixedNonNegative<tgfx::BlurFilter, &tgfx::BlurFilter::blurrinessX,
                              &tgfx::BlurFilter::setBlurrinessX>,
        ReadScalar<tgfx::BlurFilter, &tgfx::BlurFilter::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY",
        WriteMixedNonNegative<tgfx::BlurFilter, &tgfx::BlurFilter::blurrinessY,
                              &tgfx::BlurFilter::setBlurrinessY>,
        ReadScalar<tgfx::BlurFilter, &tgfx::BlurFilter::blurrinessY>);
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
        node, "offsetX",
        WriteMixedFloat<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::offsetX,
                        &tgfx::DropShadowFilter::setOffsetX>,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY",
        WriteMixedFloat<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::offsetY,
                        &tgfx::DropShadowFilter::setOffsetY>,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::offsetY>);
    _result.binding.setAccessor(
        node, "blurX",
        WriteMixedNonNegative<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::blurrinessX,
                              &tgfx::DropShadowFilter::setBlurrinessX>,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY",
        WriteMixedNonNegative<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::blurrinessY,
                              &tgfx::DropShadowFilter::setBlurrinessY>,
        ReadScalar<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::blurrinessY>);
    _result.binding.setAccessor(
        node, "color",
        WriteMixedColor<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::color,
                        &tgfx::DropShadowFilter::setColor>,
        ReadColorChannel<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::color>);
    _result.binding.setAccessor(
        node, "shadowOnly", WriteDropShadowFilterShadowOnly,
        ReadBoolean<tgfx::DropShadowFilter, &tgfx::DropShadowFilter::dropsShadowOnly>);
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
        node, "offsetX",
        WriteMixedFloat<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::offsetX,
                        &tgfx::InnerShadowFilter::setOffsetX>,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::offsetX>);
    _result.binding.setAccessor(
        node, "offsetY",
        WriteMixedFloat<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::offsetY,
                        &tgfx::InnerShadowFilter::setOffsetY>,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::offsetY>);
    _result.binding.setAccessor(
        node, "blurX",
        WriteMixedNonNegative<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::blurrinessX,
                              &tgfx::InnerShadowFilter::setBlurrinessX>,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::blurrinessX>);
    _result.binding.setAccessor(
        node, "blurY",
        WriteMixedNonNegative<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::blurrinessY,
                              &tgfx::InnerShadowFilter::setBlurrinessY>,
        ReadScalar<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::blurrinessY>);
    _result.binding.setAccessor(
        node, "color",
        WriteMixedColor<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::color,
                        &tgfx::InnerShadowFilter::setColor>,
        ReadColorChannel<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::color>);
    _result.binding.setAccessor(
        node, "shadowOnly", WriteInnerShadowFilterShadowOnly,
        ReadBoolean<tgfx::InnerShadowFilter, &tgfx::InnerShadowFilter::innerShadowOnly>);
  }

  void bindBlendFilterChannels(const BlendFilter* node) {
    _result.binding.setAccessor(
        node, "color",
        WriteMixedColor<tgfx::BlendFilter, &tgfx::BlendFilter::color, &tgfx::BlendFilter::setColor>,
        ReadColorChannel<tgfx::BlendFilter, &tgfx::BlendFilter::color>);
  }

  void bindNoiseFilterChannels(const pagx::NoiseFilter* node) {
    _result.binding.setAccessor(node, "size",
                                WriteMixedPositive<tgfx::NoiseFilter, &tgfx::NoiseFilter::size,
                                                   &tgfx::NoiseFilter::setSize>,
                                ReadScalar<tgfx::NoiseFilter, &tgfx::NoiseFilter::size>);
    _result.binding.setAccessor(node, "density",
                                WriteMixedAlpha<tgfx::NoiseFilter, &tgfx::NoiseFilter::density,
                                                &tgfx::NoiseFilter::setDensity>,
                                ReadScalar<tgfx::NoiseFilter, &tgfx::NoiseFilter::density>);
    _result.binding.setAccessor(
        node, "seed",
        WriteMixedFloat<tgfx::NoiseFilter, &tgfx::NoiseFilter::seed, &tgfx::NoiseFilter::setSeed>,
        ReadScalar<tgfx::NoiseFilter, &tgfx::NoiseFilter::seed>);
    switch (node->mode) {
      case NoiseMode::Mono:
        _result.binding.setAccessor(
            node, "color",
            WriteMixedColor<tgfx::MonoNoiseFilter, &tgfx::MonoNoiseFilter::color,
                            &tgfx::MonoNoiseFilter::setColor>,
            ReadColorChannel<tgfx::MonoNoiseFilter, &tgfx::MonoNoiseFilter::color>);
        break;
      case NoiseMode::Duo:
        _result.binding.setAccessor(
            node, "firstColor",
            WriteMixedColor<tgfx::DuoNoiseFilter, &tgfx::DuoNoiseFilter::firstColor,
                            &tgfx::DuoNoiseFilter::setFirstColor>,
            ReadColorChannel<tgfx::DuoNoiseFilter, &tgfx::DuoNoiseFilter::firstColor>);
        _result.binding.setAccessor(
            node, "secondColor",
            WriteMixedColor<tgfx::DuoNoiseFilter, &tgfx::DuoNoiseFilter::secondColor,
                            &tgfx::DuoNoiseFilter::setSecondColor>,
            ReadColorChannel<tgfx::DuoNoiseFilter, &tgfx::DuoNoiseFilter::secondColor>);
        break;
      case NoiseMode::Multi:
        _result.binding.setAccessor(
            node, "opacity",
            WriteMixedAlpha<tgfx::MultiNoiseFilter, &tgfx::MultiNoiseFilter::opacity,
                            &tgfx::MultiNoiseFilter::setOpacity>,
            ReadScalar<tgfx::MultiNoiseFilter, &tgfx::MultiNoiseFilter::opacity>);
        break;
    }
  }

  template <float (tgfx::TextureFilter::*Getter)() const,
            void (tgfx::TextureFilter::*Setter)(float), int Component>
  static void WriteTextureFilterParameter(void* object, const KeyValue& value, float mix) {
    auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return;
    }
    auto* filter = static_cast<tgfx::TextureFilter*>(object);
    float parameters[3] = {filter->sizeX(), filter->sizeY(), filter->radius()};
    parameters[Component] = MixFloat((filter->*Getter)(), *v, mix);
    auto normalized = NormalizeTextureFilterParams(parameters[0], parameters[1], parameters[2]);
    (filter->*Setter)(Component == 0   ? normalized.sizeX
                      : Component == 1 ? normalized.sizeY
                                       : normalized.radius);
  }

  static void WriteTextureFilterSizeX(void* object, const KeyValue& value, float mix) {
    WriteTextureFilterParameter<&tgfx::TextureFilter::sizeX, &tgfx::TextureFilter::setSizeX, 0>(
        object, value, mix);
  }

  static void WriteTextureFilterSizeY(void* object, const KeyValue& value, float mix) {
    WriteTextureFilterParameter<&tgfx::TextureFilter::sizeY, &tgfx::TextureFilter::setSizeY, 1>(
        object, value, mix);
  }

  static void WriteTextureFilterRadius(void* object, const KeyValue& value, float mix) {
    WriteTextureFilterParameter<&tgfx::TextureFilter::radius, &tgfx::TextureFilter::setRadius, 2>(
        object, value, mix);
  }

  void bindTextureFilterChannels(const pagx::TextureFilter* node) {
    _result.binding.setAccessor(node, "sizeX", WriteTextureFilterSizeX,
                                ReadScalar<tgfx::TextureFilter, &tgfx::TextureFilter::sizeX>);
    _result.binding.setAccessor(node, "sizeY", WriteTextureFilterSizeY,
                                ReadScalar<tgfx::TextureFilter, &tgfx::TextureFilter::sizeY>);
    _result.binding.setAccessor(node, "radius", WriteTextureFilterRadius,
                                ReadScalar<tgfx::TextureFilter, &tgfx::TextureFilter::radius>);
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
        return tgfx::ColorMatrixFilter::Make(filter->matrix);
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
      case NodeType::TextureFilter: {
        auto filter = static_cast<const pagx::TextureFilter*>(node);
        auto normalized =
            NormalizeTextureFilterParams(filter->sizeX, filter->sizeY, filter->radius);
        auto tgfxFilter =
            tgfx::TextureFilter::Make(normalized.sizeX, normalized.sizeY, normalized.radius,
                                      filter->seed, filter->clipToShape);
        _result.binding.set(filter, tgfxFilter);
        bindTextureFilterChannels(filter);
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
  const bool _runtime;
  LayerBuildResult _result = {};
  std::vector<std::tuple<std::shared_ptr<tgfx::Layer>, const Layer*, const Layer*,
                         tgfx::LayerMaskType>>
      _pendingMasks = {};
  // Maps pagx Image node pointers to their tgfx::Image wrappers. The cache only lives for one
  // build, so its raw pointer keys are valid for that build's document snapshot.
  const PAGXDocument* _document = nullptr;
  std::shared_ptr<GlyphRunMappingTable> _mappingTable = nullptr;
  bool _mappingTableBuilt = false;
  std::unordered_map<const Image*, std::shared_ptr<tgfx::Image>> _imageCache = {};
  // TextBlob fingerprint cache. Keyed by FNV-1a 64-bit hash over every BuildTextBlob input.
  // glyphSum acts as a secondary check guarding against the (vanishingly rare) hash collision.
  // Sharing the same TextBlob shared_ptr across many Text nodes is what reclaims the bulk of the
  // per-Text glyph-path memory cost we observed at 0% reuse before the cache was added.
  struct TextBlobCacheEntry {
    size_t glyphSum = 0;
    std::shared_ptr<tgfx::TextBlob> textBlob;
    std::vector<tgfx::Point> anchors;
  };
  std::unordered_map<uint64_t, TextBlobCacheEntry> _textBlobCache = {};
  struct PreparedTextBlob {
    std::shared_ptr<tgfx::TextBlob> textBlob = nullptr;
    std::vector<tgfx::Point> anchors = {};
  };
  std::unordered_map<const Text*, PreparedTextBlob> _preparedTextBlobs = {};
  struct VectorParentContext {
    std::shared_ptr<tgfx::VectorGroup> group = nullptr;
    std::shared_ptr<tgfx::VectorLayer> layer = nullptr;
    std::vector<std::shared_ptr<tgfx::VectorElement>>* elements = nullptr;
  };
  VectorParentContext* _vectorParent = nullptr;
};

// Runtime build variant. Adds the "live" runtime structure the static base omits:
//   - Composition slots are left empty for the runtime PAGComposition to populate per-slot.
//   - Each Text is wired to a TextHolder so ViewModel/Animation can reshape it at draw time.
// Used by PAGScene / PAGComposition (BuildForRuntime / BuildCompositionSubtree / BuildLayerInto /
// RefreshLayerInPlace). The static base is used for one-shot rendering (CLI / optimizer / export).
class RuntimeLayerBuilderContext : public LayerBuilderContext {
 public:
  RuntimeLayerBuilderContext() : LayerBuilderContext(true) {
  }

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
    TextLayout::CollectTextElements(node->elements, childText);
    if (childText.empty()) {
      return convertGroup(node);
    }
    // Build one shared TextHolder for the box: all child Texts share a single line-breaking layout,
    // so they reshape together. The context is published on the instance for the duration of the
    // subtree build so wireTextRuntime() can read it as each child Text is converted (Texts may sit
    // under intermediate Groups), then cleared on return.
    TextBoxConvertContext context = {};
    context.holder = std::make_shared<TextHolder>(MakeTextBoxParams(node), node);
    const TextBoxConvertContext* previous = _textBoxContext;
    _textBoxContext = &context;
    auto group = convertGroup(node);
    _textBoxContext = previous;
    _result.binding.registerTextHolder(context.holder);
    return group;
  }

  void wireTextRuntime(Text* node, TextRuntimeTarget* target) override {
    std::shared_ptr<tgfx::VectorGroup> parentGroup =
        _vectorParent != nullptr ? _vectorParent->group : nullptr;
    std::shared_ptr<tgfx::VectorLayer> parentLayer =
        _vectorParent != nullptr ? _vectorParent->layer : nullptr;
    std::shared_ptr<tgfx::VectorElement> placeholder = nullptr;
    if (target->rawObject() == nullptr && _vectorParent != nullptr &&
        _vectorParent->elements != nullptr) {
      placeholder = tgfx::VectorGroup::Make();
      _vectorParent->elements->push_back(placeholder);
      _result.binding.trackPlaceholder(node, placeholder.get());
    }
    const TextBoxConvertContext* textBoxContext = _textBoxContext;
    if (textBoxContext != nullptr && textBoxContext->holder != nullptr) {
      textBoxContext->holder->addEntry(node, target, MakeGlyphParams(node), std::move(parentGroup),
                                       std::move(parentLayer), std::move(placeholder),
                                       target->shapePath);
      target->holder = textBoxContext->holder;
    } else {
      auto holder = std::make_shared<TextHolder>(MakeStandaloneParams(node));
      holder->addEntry(node, target, MakeGlyphParams(node), std::move(parentGroup),
                       std::move(parentLayer), std::move(placeholder), target->shapePath);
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
