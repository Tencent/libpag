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
#include <string>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTextureFilterUtils.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextureFilterUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

using pag::FloatNearlyZero;

bool IsCssAnimatableFilter(const LayerFilter* filter) {
  if (filter == nullptr) {
    return false;
  }
  if (filter->nodeType() == NodeType::BlurFilter) {
    return true;
  }
  if (filter->nodeType() == NodeType::DropShadowFilter) {
    auto* shadow = static_cast<const DropShadowFilter*>(filter);
    // `drop-shadow()` paints the source too, so a shadow-only stage has no CSS equivalent, and the
    // single radius it takes cannot carry separate x/y blur.
    return shadow->blurX == shadow->blurY && !shadow->shadowOnly;
  }
  return false;
}

// Emits a feColorMatrix that extracts the alpha channel of `currentInput` into a fresh result
// node, but only if the cached `alphaResult` is stale. Mutates the four pipeline state
// variables in place (allocating a fresh result name through `si`) and returns the name of the
// alpha-only result that downstream filter primitives should reference. The four references
// match the local pipeline state of writeFilterDefs verbatim so the helper reads as if it were
// still inline; pulling them out as parameters lets writeFilterDefs avoid a local lambda per
// the project's no-lambda rule.
static std::string EnsurePipelineAlpha(HTMLBuilder* defs, int& si, const std::string& currentInput,
                                       std::string& alphaResult, bool& alphaDirty) {
  if (!alphaDirty) {
    return alphaResult;
  }
  std::string aId = "a" + std::to_string(si++);
  defs->openTag("feColorMatrix");
  defs->addAttr("in", currentInput);
  defs->addAttr("type", "matrix");
  defs->addAttr("values", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0");
  defs->addAttr("result", aId);
  defs->closeTagSelfClosing();
  alphaResult = aId;
  alphaDirty = false;
  return alphaResult;
}

static void AppendTextureFilterPrimitive(HTMLBuilder* defs, const TextureFilter* texture, int& si,
                                         std::string& currentInput) {
  auto params = MakeSVGTextureFilterParams(texture);
  // Preserve an identity Texture primitive so the HTML round-trip retains the filter type and
  // editable parameters.
  std::string i = std::to_string(si++);
  std::string noiseId = "textureNoise" + i;
  defs->openTag("feTurbulence");
  defs->addAttr("baseFrequency",
                FloatToString(params.frequencyX) + " " + FloatToString(params.frequencyY));
  defs->addAttr("type", "fractalNoise");
  defs->addAttr("numOctaves", "3");
  defs->addAttr("seed", std::to_string(params.svgSeed));
  defs->addAttr("data-pagx-seed", std::to_string(params.seed));
  defs->addAttr("data-pagx-size-x", FloatToString(params.sizeX));
  defs->addAttr("data-pagx-size-y", FloatToString(params.sizeY));
  defs->addAttr("data-pagx-radius", FloatToString(params.radius));
  defs->addAttr("result", noiseId);
  defs->closeTagSelfClosing();

  std::string displacedId = "textureDisplaced" + i;
  defs->openTag("feDisplacementMap");
  defs->addAttr("in", currentInput);
  defs->addAttr("in2", noiseId);
  defs->addAttr("scale", FloatToString(params.displacementScale));
  defs->addAttr("xChannelSelector", "R");
  defs->addAttr("yChannelSelector", "G");
  defs->addAttr("result", displacedId);
  defs->closeTagSelfClosing();
  if (!params.clipToShape) {
    currentInput = displacedId;
    return;
  }

  std::string clippedId = "textureClipped" + i;
  defs->openTag("feComposite");
  defs->addAttr("in", displacedId);
  defs->addAttr("in2", currentInput);
  defs->addAttr("operator", "atop");
  defs->addAttr("result", clippedId);
  defs->closeTagSelfClosing();
  currentInput = clippedId;
}

namespace {

struct FilterPipelineState {
  HTMLBuilder* defs = nullptr;
  HTMLWriterContext* context = nullptr;
  int resultIndex = 0;
  std::string currentInput = "SourceGraphic";
  std::string alphaResult = "SourceAlpha";
  bool alphaDirty = false;
};

void WriteFilterFloodId(FilterPipelineState& state, const LayerFilter* filter) {
  // Colour channels animate flood-color on this element; the surrounding geometry is static.
  auto floodIt = state.context->animation.filterFloodIds.find(filter);
  if (floodIt != state.context->animation.filterFloodIds.end()) {
    state.defs->addAttr("id", floodIt->second);
  }
}

void WriteBlurFilterPrimitive(FilterPipelineState& state, const BlurFilter* blur) {
  // TODO: BlurFilter.tileMode is ignored. SVG feGaussianBlur has no equivalent of
  // TileMode (Clamp/Repeat/Mirror/Decal); it always uses Decal-like behavior.
  std::string blurId = "blur" + std::to_string(state.resultIndex++);
  state.defs->openTag("feGaussianBlur");
  state.defs->addAttr("in", state.currentInput);
  std::string sd = CssFloatToString(blur->blurX);
  if (blur->blurX != blur->blurY) {
    sd += " " + CssFloatToString(blur->blurY);
  }
  state.defs->addAttr("stdDeviation", sd);
  state.defs->addAttr("result", blurId);
  state.defs->closeTagSelfClosing();
  state.currentInput = blurId;
  state.alphaDirty = true;
}

void WriteDropShadowFilterPrimitive(FilterPipelineState& state, const DropShadowFilter* shadow) {
  std::string i = std::to_string(state.resultIndex++);
  std::string alphaIn = EnsurePipelineAlpha(state.defs, state.resultIndex, state.currentInput,
                                            state.alphaResult, state.alphaDirty);
  state.defs->openTag("feGaussianBlur");
  state.defs->addAttr("in", alphaIn);
  std::string sd = CssFloatToString(shadow->blurX);
  if (shadow->blurX != shadow->blurY) {
    sd += " " + CssFloatToString(shadow->blurY);
  }
  state.defs->addAttr("stdDeviation", sd);
  state.defs->addAttr("result", "sBlur" + i);
  state.defs->closeTagSelfClosing();
  std::string offsetRes = "sBlur" + i;
  if (!FloatNearlyZero(shadow->offsetX) || !FloatNearlyZero(shadow->offsetY)) {
    state.defs->openTag("feOffset");
    state.defs->addAttr("in", offsetRes);
    if (!FloatNearlyZero(shadow->offsetX)) {
      state.defs->addAttr("dx", CssFloatToString(shadow->offsetX));
    }
    if (!FloatNearlyZero(shadow->offsetY)) {
      state.defs->addAttr("dy", CssFloatToString(shadow->offsetY));
    }
    state.defs->addAttr("result", "sOff" + i);
    state.defs->closeTagSelfClosing();
    offsetRes = "sOff" + i;
  }
  state.defs->openTag("feColorMatrix");
  state.defs->addAttr("in", offsetRes);
  state.defs->addAttr("type", "matrix");
  state.defs->addAttr("values", "0 0 0 0 " + CssFloatToString(shadow->color.red) + " 0 0 0 0 " +
                                    CssFloatToString(shadow->color.green) + " 0 0 0 0 " +
                                    CssFloatToString(shadow->color.blue) + " 0 0 0 " +
                                    CssFloatToString(shadow->color.alpha) + " 0");
  state.defs->addAttr("result", "sDrop" + i);
  state.defs->closeTagSelfClosing();
  if (shadow->shadowOnly) {
    // The next stage consumes the shadow-coloured alpha without restoring the source.
    state.currentInput = "sDrop" + i;
  } else {
    // feMerge stacks bottom-first, so the shadow is emitted before the source.
    state.defs->openTag("feMerge");
    state.defs->addAttr("result", "sMerged" + i);
    state.defs->closeTagStart();
    state.defs->openTag("feMergeNode");
    state.defs->addAttr("in", "sDrop" + i);
    state.defs->closeTagSelfClosing();
    state.defs->openTag("feMergeNode");
    state.defs->addAttr("in", state.currentInput);
    state.defs->closeTagSelfClosing();
    state.defs->closeTag();
    state.currentInput = "sMerged" + i;
  }
  state.alphaDirty = true;
}

void WriteInnerShadowFilterPrimitive(FilterPipelineState& state, const InnerShadowFilter* shadow) {
  std::string i = std::to_string(state.resultIndex++);
  std::string alphaIn = EnsurePipelineAlpha(state.defs, state.resultIndex, state.currentInput,
                                            state.alphaResult, state.alphaDirty);
  // Invert the source alpha so the blurred result bleeds inward from every edge. The arithmetic
  // SourceAlpha - offsetAlpha alternative only leaves a faint one-sided band.
  state.defs->openTag("feComponentTransfer");
  state.defs->addAttr("in", alphaIn);
  state.defs->addAttr("result", "iInv" + i);
  state.defs->closeTagStart();
  state.defs->openTag("feFuncA");
  state.defs->addAttr("type", "table");
  state.defs->addAttr("tableValues", "1 0");
  state.defs->closeTagSelfClosing();
  state.defs->closeTag();
  std::string sd = CssFloatToString(shadow->blurX);
  if (shadow->blurX != shadow->blurY) {
    sd += " " + CssFloatToString(shadow->blurY);
  }
  state.defs->openTag("feGaussianBlur");
  state.defs->addAttr("in", "iInv" + i);
  state.defs->addAttr("stdDeviation", sd);
  state.defs->addAttr("result", "iBlur" + i);
  state.defs->closeTagSelfClosing();
  std::string blurredResult = "iBlur" + i;
  if (!FloatNearlyZero(shadow->offsetX) || !FloatNearlyZero(shadow->offsetY)) {
    state.defs->openTag("feOffset");
    state.defs->addAttr("in", blurredResult);
    if (!FloatNearlyZero(shadow->offsetX)) {
      state.defs->addAttr("dx", CssFloatToString(shadow->offsetX));
    }
    if (!FloatNearlyZero(shadow->offsetY)) {
      state.defs->addAttr("dy", CssFloatToString(shadow->offsetY));
    }
    state.defs->addAttr("result", "iOff" + i);
    state.defs->closeTagSelfClosing();
    blurredResult = "iOff" + i;
  }
  state.defs->openTag("feFlood");
  WriteFilterFloodId(state, shadow);
  state.defs->addAttr("flood-color", ColorToSVGHex(shadow->color));
  if (shadow->color.alpha < 1.0f) {
    state.defs->addAttr("flood-opacity", CssFloatToString(shadow->color.alpha));
  }
  state.defs->addAttr("result", "iFlood" + i);
  state.defs->closeTagSelfClosing();
  state.defs->openTag("feComposite");
  state.defs->addAttr("in", "iFlood" + i);
  state.defs->addAttr("in2", blurredResult);
  state.defs->addAttr("operator", "in");
  state.defs->addAttr("result", "iShadow" + i);
  state.defs->closeTagSelfClosing();
  state.defs->openTag("feComposite");
  state.defs->addAttr("in", "iShadow" + i);
  state.defs->addAttr("in2", alphaIn);
  state.defs->addAttr("operator", "in");
  state.defs->addAttr("result", "iClip" + i);
  state.defs->closeTagSelfClosing();
  if (shadow->shadowOnly) {
    state.currentInput = "iClip" + i;
    state.alphaDirty = true;
  } else {
    state.defs->openTag("feMerge");
    state.defs->addAttr("result", "iMerged" + i);
    state.defs->closeTagStart();
    state.defs->openTag("feMergeNode");
    state.defs->addAttr("in", state.currentInput);
    state.defs->closeTagSelfClosing();
    state.defs->openTag("feMergeNode");
    state.defs->addAttr("in", "iClip" + i);
    state.defs->closeTagSelfClosing();
    state.defs->closeTag();
    state.currentInput = "iMerged" + i;
    state.alphaResult = alphaIn;
    state.alphaDirty = false;
  }
}

void WriteColorMatrixFilterPrimitive(FilterPipelineState& state,
                                     const ColorMatrixFilter* colorMatrix) {
  std::string matrixId = "cm" + std::to_string(state.resultIndex++);
  state.defs->openTag("feColorMatrix");
  state.defs->addAttr("in", state.currentInput);
  state.defs->addAttr("type", "matrix");
  std::string values;
  for (size_t j = 0; j < colorMatrix->matrix.size(); j++) {
    if (j > 0) {
      values += ' ';
    }
    values += CssFloatToString(colorMatrix->matrix[j]);
  }
  state.defs->addAttr("values", values);
  state.defs->addAttr("result", matrixId);
  state.defs->closeTagSelfClosing();
  state.currentInput = matrixId;
  state.alphaDirty = true;
}

void WriteBlendFilterPrimitive(FilterPipelineState& state, const BlendFilter* blend) {
  std::string i = std::to_string(state.resultIndex++);
  std::string alphaIn = EnsurePipelineAlpha(state.defs, state.resultIndex, state.currentInput,
                                            state.alphaResult, state.alphaDirty);
  state.defs->openTag("feFlood");
  WriteFilterFloodId(state, blend);
  state.defs->addAttr("flood-color", ColorToSVGHex(blend->color));
  if (blend->color.alpha < 1.0f) {
    state.defs->addAttr("flood-opacity", CssFloatToString(blend->color.alpha));
  }
  state.defs->addAttr("result", "bFlood" + i);
  state.defs->closeTagSelfClosing();
  state.defs->openTag("feBlend");
  state.defs->addAttr("in", "bFlood" + i);
  state.defs->addAttr("in2", state.currentInput);
  auto mode = BlendModeToMixBlendMode(blend->blendMode);
  if (mode) {
    state.defs->addAttr("mode", mode);
  }
  state.defs->addAttr("result", "bBlend" + i);
  state.defs->closeTagSelfClosing();
  state.defs->openTag("feComposite");
  state.defs->addAttr("in", "bBlend" + i);
  state.defs->addAttr("in2", alphaIn);
  state.defs->addAttr("operator", "in");
  state.defs->addAttr("result", "bClip" + i);
  state.defs->closeTagSelfClosing();
  state.currentInput = "bClip" + i;
  // Blend preserves the alpha shape it was clipped against.
  state.alphaResult = alphaIn;
  state.alphaDirty = false;
}

void WriteTextureFilterPrimitive(FilterPipelineState& state, const TextureFilter* texture) {
  AppendTextureFilterPrimitive(state.defs, texture, state.resultIndex, state.currentInput);
  state.alphaDirty = true;
}

}  // namespace

//==============================================================================
// HTMLWriter – mirror-tile eligibility
//==============================================================================

bool HTMLWriter::NeedsMirrorTiling(const Layer* layer) {
  // Guard: need exactly one filter that is a BlurFilter with tileMode=Mirror, and no layer
  // styles (which would need to be applied outside the tile container and require separate
  // stacking-context handling). Mixed filter chains also fall through because the tile wrapper
  // would need to participate in those filter stages.
  if (!layer->styles.empty()) {
    return false;
  }
  if (layer->filters.size() != 1) {
    return false;
  }
  auto* f = layer->filters[0];
  if (f->nodeType() != NodeType::BlurFilter) {
    return false;
  }
  auto* bf = static_cast<const BlurFilter*>(f);
  return bf->tileMode == TileMode::Mirror;
}

//==============================================================================
// HTMLWriter – filter defs
//==============================================================================

const LayerBuildResult& HTMLWriter::ensureBuildResult() {
  if (_buildResult == nullptr) {
    if (_ctx->layerBuildResult == nullptr) {
      _ctx->layerBuildResult =
          std::make_shared<LayerBuildResult>(LayerBuilder::BuildWithMap(_document));
    }
    _buildResult = _ctx->layerBuildResult;
  }
  return *_buildResult;
}

bool HTMLWriter::NeedsSVGFilter(const std::vector<LayerFilter*>& filters) {
  for (const auto* filter : filters) {
    auto type = filter->nodeType();
    if (type == NodeType::BlurFilter) {
      auto blur = static_cast<const BlurFilter*>(filter);
      if (blur->blurX != blur->blurY) {
        return true;
      }
    } else if (type == NodeType::DropShadowFilter) {
      auto shadow = static_cast<const DropShadowFilter*>(filter);
      if (shadow->blurX != shadow->blurY || shadow->shadowOnly) {
        return true;
      }
    } else if (type == NodeType::InnerShadowFilter || type == NodeType::ColorMatrixFilter ||
               type == NodeType::BlendFilter || type == NodeType::TextureFilter) {
      return true;
    }
  }
  return false;
}

HTMLWriter::LayerFilterPlan HTMLWriter::buildFilterPlan(const std::vector<LayerFilter*>& filters,
                                                        const Layer* layer,
                                                        bool hasEffectiveTexture) {
  LayerFilterPlan plan = {};
  plan.signature = "chain:";
  for (auto* filter : filters) {
    plan.signature += std::to_string(static_cast<int>(filter->nodeType())) + ":";
    switch (filter->nodeType()) {
      case NodeType::BlurFilter: {
        auto blur = static_cast<const BlurFilter*>(filter);
        plan.signature += CssFloatToString(blur->blurX) + "," + CssFloatToString(blur->blurY) +
                          "," + std::to_string(static_cast<int>(blur->tileMode));
        break;
      }
      case NodeType::DropShadowFilter: {
        auto shadow = static_cast<const DropShadowFilter*>(filter);
        plan.signature += CssFloatToString(shadow->offsetX) + "," +
                          CssFloatToString(shadow->offsetY) + "," +
                          CssFloatToString(shadow->blurX) + "," + CssFloatToString(shadow->blurY) +
                          "," + ColorToRGBA(shadow->color) + "," + (shadow->shadowOnly ? "1" : "0");
        break;
      }
      case NodeType::InnerShadowFilter: {
        auto shadow = static_cast<const InnerShadowFilter*>(filter);
        plan.signature += CssFloatToString(shadow->offsetX) + "," +
                          CssFloatToString(shadow->offsetY) + "," +
                          CssFloatToString(shadow->blurX) + "," + CssFloatToString(shadow->blurY) +
                          "," + ColorToRGBA(shadow->color) + "," + (shadow->shadowOnly ? "1" : "0");
        break;
      }
      case NodeType::ColorMatrixFilter: {
        auto colorMatrix = static_cast<const ColorMatrixFilter*>(filter);
        for (const auto value : colorMatrix->matrix) {
          plan.signature += CssFloatToString(value) + ",";
        }
        break;
      }
      case NodeType::BlendFilter: {
        auto blend = static_cast<const BlendFilter*>(filter);
        plan.signature +=
            std::to_string(static_cast<int>(blend->blendMode)) + "," + ColorToRGBA(blend->color);
        break;
      }
      case NodeType::TextureFilter: {
        auto texture = static_cast<const TextureFilter*>(filter);
        auto params = MakeSVGTextureFilterParams(texture);
        plan.signature += FloatToString(params.sizeX) + "," + FloatToString(params.sizeY) + "," +
                          FloatToString(params.radius) + "," + std::to_string(params.seed) + "," +
                          (params.clipToShape ? "1" : "0");
        plan.textureMargin += TextureFilterOutset(texture);
        break;
      }
      default:
        break;
    }
    plan.signature += "|";
  }

  plan.layoutBounds = layer->layoutBounds();
  // Identity TextureFilters have no visual effect, so keep the legacy percentage region instead of
  // tightening the chain to the static content bounds. Live animation can outgrow those bounds, so
  // keep the percentage region when animation blocked native baking.
  plan.useRuntimeBounds =
      hasEffectiveTexture && _ctx->animation.textureBakeAnimatedLayers.count(layer) == 0;
  if (plan.useRuntimeBounds) {
    auto runtimeLayer = ensureBuildResult().getLayer(layer);
    if (runtimeLayer != nullptr) {
      plan.runtimeBounds = runtimeLayer->getBounds(runtimeLayer.get());
      // The filter is applied to the layer div, whose contents are shifted by both the Repeater
      // origin adjustment and scrollRect's (-x, -y) viewport translation.
      float offsetX = _ctx->repeaterOriginOffsetX;
      float offsetY = _ctx->repeaterOriginOffsetY;
      if (layer->hasScrollRect) {
        offsetX += layer->scrollRect.x;
        offsetY += layer->scrollRect.y;
      }
      if (!FloatNearlyZero(offsetX) || !FloatNearlyZero(offsetY)) {
        plan.runtimeBounds.offset(-offsetX, -offsetY);
      }
    }
    if (!plan.runtimeBounds.isEmpty()) {
      plan.signature += "bounds:" + FloatToString(plan.runtimeBounds.left) + "," +
                        FloatToString(plan.runtimeBounds.top) + "," +
                        FloatToString(plan.runtimeBounds.width()) + "," +
                        FloatToString(plan.runtimeBounds.height());
    } else {
      plan.signature += "layout:" + FloatToString(plan.layoutBounds.x) + "," +
                        FloatToString(plan.layoutBounds.y) + "," +
                        FloatToString(plan.layoutBounds.width) + "," +
                        FloatToString(plan.layoutBounds.height);
    }
  } else if (plan.textureMargin > 0.0f) {
    // Percentage regions depend on the layer size through textureMargin / layoutBounds.
    plan.signature += "pct:" + FloatToString(plan.layoutBounds.width) + "," +
                      FloatToString(plan.layoutBounds.height);
  }
  return plan;
}

void HTMLWriter::writeFilterRegion(const LayerFilterPlan& plan) {
  if (plan.useRuntimeBounds && !plan.runtimeBounds.isEmpty()) {
    // The runtime layer owns the complete composed filter bounds, including blur and displacement
    // margins. Percentage regions derived from the layout box can clip small artwork.
    _defs->addAttr("filterUnits", "userSpaceOnUse");
    _defs->addAttr("x", FloatToString(plan.runtimeBounds.left));
    _defs->addAttr("y", FloatToString(plan.runtimeBounds.top));
    _defs->addAttr("width", FloatToString(plan.runtimeBounds.width()));
    _defs->addAttr("height", FloatToString(plan.runtimeBounds.height()));
  } else {
    auto extentX = 50.0f;
    auto extentY = 50.0f;
    if (plan.textureMargin > 0.0f) {
      if (plan.layoutBounds.width > 0.0f) {
        extentX += std::ceil(plan.textureMargin * 100.0f / plan.layoutBounds.width);
      }
      if (plan.layoutBounds.height > 0.0f) {
        extentY += std::ceil(plan.textureMargin * 100.0f / plan.layoutBounds.height);
      }
    }
    _defs->addAttr("x", "-" + CssFloatToString(extentX) + "%");
    _defs->addAttr("y", "-" + CssFloatToString(extentY) + "%");
    _defs->addAttr("width", CssFloatToString(100.0f + 2.0f * extentX) + "%");
    _defs->addAttr("height", CssFloatToString(100.0f + 2.0f * extentY) + "%");
  }
  _defs->addAttr("color-interpolation-filters", "sRGB");
}

std::string HTMLWriter::writeFilterDefs(const std::vector<LayerFilter*>& filters,
                                        const Layer* layer) {
  if (filters.empty()) {
    return {};
  }
  bool containsEffectiveTexture = false;
  for (const auto* filter : filters) {
    if (filter != nullptr && filter->nodeType() == NodeType::TextureFilter) {
      auto* texture = static_cast<const TextureFilter*>(filter);
      containsEffectiveTexture |=
          !IsTextureFilterIdentity(texture->sizeX, texture->sizeY, texture->radius);
    }
  }
  if (containsEffectiveTexture && _ctx->textureFallbackLayers.insert(layer).second) {
    auto name = layer != nullptr && !layer->id.empty() ? layer->id : std::string("(unnamed)");
    auto reason = _ctx->textureFallbackReasons.find(layer);
    if (reason != _ctx->textureFallbackReasons.end()) {
      _ctx->addWarning("HTMLExporter: warning: TextureFilter on layer '" + name + "' " +
                       reason->second +
                       "; using the HTML feTurbulence approximation because rendered pixels may "
                       "differ from the native PAGX output.");
    } else {
      _ctx->addWarning("HTMLExporter: warning: TextureFilter on layer '" + name +
                       "' uses an feTurbulence approximation; rendered pixels may differ from the "
                       "native PAGX output.");
    }
  }
  if (!NeedsSVGFilter(filters)) {
    std::string css;
    for (auto* f : filters) {
      if (!css.empty()) {
        css += ' ';
      }
      if (f->nodeType() == NodeType::BlurFilter) {
        auto b = static_cast<const BlurFilter*>(f);
        css += "blur(" + CssFloatToString(b->blurX) + "px)";
      } else if (f->nodeType() == NodeType::DropShadowFilter) {
        auto s = static_cast<const DropShadowFilter*>(f);
        css += "drop-shadow(" + CssFloatToString(s->offsetX) + "px " +
               CssFloatToString(s->offsetY) + "px " + CssFloatToString(s->blurX) + "px " +
               ColorToRGBA(s->color) + ")";
      }
    }
    return css;
  }

  auto plan = buildFilterPlan(filters, layer, containsEffectiveTexture);
  auto cachedId = lookupFilterId(plan.signature);
  if (!cachedId.empty()) {
    return "url(#" + cachedId + ")";
  }
  std::string fid = _ctx->nextId("filter");
  _defs->openTag("filter");
  _defs->addAttr("id", fid);
  writeFilterRegion(plan);
  _defs->closeTagStart();

  // Each filter consumes the previous RGBA result and advances the shared pipeline. Keeping that
  // state explicit prevents individual primitives from duplicating the alpha/cache rules.
  FilterPipelineState state = {};
  state.defs = _defs;
  state.context = _ctx;
  for (auto* filter : filters) {
    switch (filter->nodeType()) {
      case NodeType::BlurFilter:
        WriteBlurFilterPrimitive(state, static_cast<const BlurFilter*>(filter));
        break;
      case NodeType::DropShadowFilter:
        WriteDropShadowFilterPrimitive(state, static_cast<const DropShadowFilter*>(filter));
        break;
      case NodeType::InnerShadowFilter:
        WriteInnerShadowFilterPrimitive(state, static_cast<const InnerShadowFilter*>(filter));
        break;
      case NodeType::ColorMatrixFilter:
        WriteColorMatrixFilterPrimitive(state, static_cast<const ColorMatrixFilter*>(filter));
        break;
      case NodeType::BlendFilter:
        WriteBlendFilterPrimitive(state, static_cast<const BlendFilter*>(filter));
        break;
      case NodeType::TextureFilter:
        WriteTextureFilterPrimitive(state, static_cast<const TextureFilter*>(filter));
        break;
      default:
        break;
    }
  }
  _defs->closeTag();
  registerFilterId(plan.signature, fid);
  return "url(#" + fid + ")";
}

std::string HTMLWriter::lookupFilterId(const std::string& signature) const {
  auto it = _ctx->filterDefIds.find(signature);
  return it != _ctx->filterDefIds.end() ? it->second : std::string();
}

void HTMLWriter::registerFilterId(const std::string& signature, const std::string& id) {
  _ctx->filterDefIds[signature] = id;
}

//==============================================================================
// HTMLWriter – mask / clip defs
//==============================================================================

std::string HTMLWriter::writeMaskCSS(const Layer* mask, MaskType type) {
  const BakedTextureLayer* bakedMask = nullptr;
  auto bakedIterator = _ctx->bakedTextureLayers.find(mask);
  if (bakedIterator != _ctx->bakedTextureLayers.end()) {
    bakedMask = &bakedIterator->second;
  }

  // Compute the mask's bounds in the masked layer's coordinate space. A rasterized mask uses the
  // filter output bounds; the vector fallback keeps the original geometry bounds.
  float minX = 1e9f;
  float minY = 1e9f;
  float maxX = -1e9f;
  float maxY = -1e9f;
  Matrix maskMatrix = BuildLayerMatrix(mask);
  if (bakedMask != nullptr) {
    const auto& bounds = bakedMask->bounds;
    Point corners[4] = {{bounds.x, bounds.y},
                        {bounds.x + bounds.width, bounds.y},
                        {bounds.x + bounds.width, bounds.y + bounds.height},
                        {bounds.x, bounds.y + bounds.height}};
    for (const auto& corner : corners) {
      auto point = maskMatrix.mapPoint(corner);
      minX = std::min(minX, point.x);
      minY = std::min(minY, point.y);
      maxX = std::max(maxX, point.x);
      maxY = std::max(maxY, point.y);
    }
  } else {
    collectMaskBounds(mask, {}, minX, minY, maxX, maxY);
  }
  if (minX >= 1e9f) {
    minX = 0;
    minY = 0;
    maxX = _ctx->docWidth;
    maxY = _ctx->docHeight;
  }

  HTMLBuilder svg(0);
  svg.openTag("svg");
  // xmlns is required for SVG inside data: URLs — the browser parses this as a standalone SVG
  // document, not as part of the HTML5 DOM where xmlns would be redundant.
  svg.addAttr("xmlns", "http://www.w3.org/2000/svg");
  float svgW = maxX - minX;
  float svgH = maxY - minY;
  svg.addAttr("width", CssFloatToString(svgW));
  svg.addAttr("height", CssFloatToString(svgH));
  // The viewBox origin must stay at 0,0. SVGImporter turns a non-zero viewBox origin into a
  // content matrix translation that is then cancelled when composed with the mask layer's own
  // matrix, so the origin shift is folded into each geometry element's transform instead.
  svg.addAttr("viewBox", "0 0 " + CssFloatToString(svgW) + " " + CssFloatToString(svgH));
  svg.closeTagStart();

  if (bakedMask != nullptr) {
    Matrix imageMatrix = Matrix::Translate(-minX, -minY) * maskMatrix;
    bool needsWrapper = !imageMatrix.isIdentity();
    if (needsWrapper) {
      svg.openTag("g");
      svg.addAttr("transform", MatrixToCSS(imageMatrix));
      svg.closeTagStart();
    }
    svg.openTag("image");
    svg.addAttr("href", bakedMask->imageSrc);
    svg.addAttr("x", CssFloatToString(bakedMask->bounds.x));
    svg.addAttr("y", CssFloatToString(bakedMask->bounds.y));
    svg.addAttr("width", CssFloatToString(bakedMask->bounds.width));
    svg.addAttr("height", CssFloatToString(bakedMask->bounds.height));
    svg.closeTagSelfClosing();
    if (needsWrapper) {
      svg.closeTag();
    }
  } else {
    int gradientIndex = 0;
    writeMaskGeometry(svg, mask, Matrix::Translate(-minX, -minY), type, 1.0f, gradientIndex);
    warnOmittedMaskTextureFilter(mask);
  }
  svg.closeTag();  // </svg>

  std::string svgContent = svg.release();
  std::string compactSVG;
  compactSVG.reserve(svgContent.size());
  for (char c : svgContent) {
    if (c != '\n') {
      compactSVG += c;
    }
  }
  std::string encoded;
  encoded.reserve(compactSVG.size() * 2);
  for (char c : compactSVG) {
    switch (c) {
      case '<':
        encoded += "%3C";
        break;
      case '>':
        encoded += "%3E";
        break;
      case '#':
        encoded += "%23";
        break;
      case '"':
        encoded += "%22";
        break;
      case '\'':
        encoded += "%27";
        break;
      default:
        encoded += c;
        break;
    }
  }
  std::string dataURI = "url('data:image/svg+xml," + encoded + "')";
  std::string css = ";-webkit-mask-image:" + dataURI;
  css += ";mask-image:" + dataURI;
  if (type == MaskType::Luminance) {
    css += ";-webkit-mask-mode:luminance;mask-mode:luminance";
  } else {
    css += ";-webkit-mask-mode:alpha;mask-mode:alpha";
  }
  // The mask SVG covers the geometry bounds starting at (minX, minY), which `collectMaskBounds`
  // resolves in the masked layer's own coordinate space — the same space CSS measures
  // `mask-position` in, because the mask layer shares the masked layer's origin. The bounds origin
  // is therefore the position verbatim, and a mask anchored at that origin emits nothing.
  float posX = minX;
  float posY = minY;
  if (!FloatNearlyZero(posX) || !FloatNearlyZero(posY)) {
    std::string px = CssFloatToString(posX) + "px";
    std::string py = CssFloatToString(posY) + "px";
    css += ";-webkit-mask-position:" + px + " " + py;
    css += ";mask-position:" + px + " " + py;
  }
  // mask-size and mask-repeat must always be pinned, not just when mask-position is used.
  // CSS defaults to `mask-size:auto` which resolves to `cover` in some browsers and to the
  // SVG's intrinsic size in others, and `mask-repeat:repeat` which would tile the mask SVG
  // across the masked element. Without explicit values a 100×100 mask on a 200×200 element
  // either stretches to fill (mask loses its clipping geometry, D1 section of
  // optimizer_all_rules) or tiles into a checkerboard. The value must match the SVG's own
  // width/height so the importer resolves a scale of exactly 1 on the way back.
  std::string sizeValue = CssFloatToString(svgW) + "px " + CssFloatToString(svgH) + "px";
  css += ";-webkit-mask-size:" + sizeValue;
  css += ";mask-size:" + sizeValue;
  css += ";-webkit-mask-repeat:no-repeat;mask-repeat:no-repeat";
  return css;
}

std::string HTMLWriter::writeAnimatedMaskDef(const Layer* mask, MaskType type) {
  std::string id = _ctx->nextId("mask");
  _defs->openTag("mask");
  _defs->addAttr("id", id);
  // userSpaceOnUse on both axes keeps the mask content in the masked element's own coordinate
  // space, which is the same space its children paint in. The region is that content's own bounds:
  // a host placed away from the origin paints at local coordinates that can be entirely negative,
  // so a region anchored on the document rect (or merely widened by a factor) still clips it.
  _defs->addAttr("maskUnits", "userSpaceOnUse");
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  collectMaskBounds(mask, Matrix::Identity(), minX, minY, maxX, maxY);
  if (!(minX <= maxX) || !(minY <= maxY)) {
    // Nothing measurable: fall back to the document rect rather than emitting an empty region.
    minX = 0.0f;
    minY = 0.0f;
    maxX = _ctx->docWidth;
    maxY = _ctx->docHeight;
  }
  // Strokes and soft edges paint slightly outside the geometry bounds.
  constexpr float kMaskRegionPadding = 2.0f;
  _defs->addAttr("x", CssFloatToString(minX - kMaskRegionPadding));
  _defs->addAttr("y", CssFloatToString(minY - kMaskRegionPadding));
  _defs->addAttr("width", CssFloatToString(maxX - minX + kMaskRegionPadding * 2.0f));
  _defs->addAttr("height", CssFloatToString(maxY - minY + kMaskRegionPadding * 2.0f));
  _defs->addAttr("maskContentUnits", "userSpaceOnUse");
  _defs->addAttr("style", type == MaskType::Luminance ? "mask-type:luminance" : "mask-type:alpha");
  _defs->closeTagStart();
  int gradientIndex = 0;
  warnOmittedMaskTextureFilter(mask);
  writeMaskGeometry(*_defs, mask, {}, type, 1.0f, gradientIndex);
  _defs->closeTag();
  return id;
}

void HTMLWriter::warnOmittedMaskTextureFilter(const Layer* mask) {
  bool hasEffectiveTexture = false;
  for (const auto* filter : mask->filters) {
    if (filter != nullptr && filter->nodeType() == NodeType::TextureFilter) {
      auto* texture = static_cast<const TextureFilter*>(filter);
      hasEffectiveTexture |=
          !IsTextureFilterIdentity(texture->sizeX, texture->sizeY, texture->radius);
    }
  }
  if (!hasEffectiveTexture || !_ctx->textureFallbackLayers.insert(mask).second) {
    return;
  }
  auto reason = _ctx->textureFallbackReasons.find(mask);
  auto suffix = reason != _ctx->textureFallbackReasons.end()
                    ? reason->second
                    : std::string("could not be rasterized");
  _ctx->addWarning("HTMLExporter: warning: TextureFilter on mask layer '" +
                   (mask->id.empty() ? std::string("(unnamed)") : mask->id) + "' " + suffix +
                   "; the mask filter was omitted.");
}

void HTMLWriter::ExpandElementBounds(const Element* element, const Matrix& combined, float& minX,
                                     float& minY, float& maxX, float& maxY, int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  float ax = 0;
  float ay = 0;
  float bx = 0;
  float by = 0;
  switch (element->nodeType()) {
    case NodeType::Rectangle: {
      auto rect = static_cast<const Rectangle*>(element);
      auto pos = rect->renderPosition();
      auto sz = rect->renderSize();
      ax = pos.x - sz.width / 2;
      ay = pos.y - sz.height / 2;
      bx = pos.x + sz.width / 2;
      by = pos.y + sz.height / 2;
      break;
    }
    case NodeType::Ellipse: {
      auto el = static_cast<const Ellipse*>(element);
      auto pos = el->renderPosition();
      auto sz = el->renderSize();
      ax = pos.x - sz.width / 2;
      ay = pos.y - sz.height / 2;
      bx = pos.x + sz.width / 2;
      by = pos.y + sz.height / 2;
      break;
    }
    case NodeType::Path: {
      auto p = static_cast<const Path*>(element);
      if (p->data == nullptr || p->data->isEmpty()) {
        return;
      }
      // GetPathSVGString bakes renderScale and renderPosition into the emitted `d`, so the
      // bounds have to apply the same mapping to stay aligned with the geometry.
      auto bounds = p->data->getBounds();
      float scale = p->renderScale();
      auto pos = p->renderPosition();
      ax = pos.x + bounds.x * scale;
      ay = pos.y + bounds.y * scale;
      bx = pos.x + (bounds.x + bounds.width) * scale;
      by = pos.y + (bounds.y + bounds.height) * scale;
      break;
    }
    case NodeType::Polystar: {
      auto ps = static_cast<const Polystar*>(element);
      if (!(ps->pointCount > 0.0f) || !std::isfinite(ps->pointCount)) {
        return;
      }
      auto pos = ps->renderPosition();
      float r = std::max(ps->renderOuterRadius(), ps->renderInnerRadius());
      ax = pos.x - r;
      ay = pos.y - r;
      bx = pos.x + r;
      by = pos.y + r;
      break;
    }
    case NodeType::Group: {
      // Groups are the common way to wrap mask shapes; fold the group transform and recurse so
      // their geometry reaches the mask SVG instead of being dropped.
      auto group = static_cast<const Group*>(element);
      Matrix groupMatrix = combined * BuildGroupMatrix(group);
      for (auto* child : group->elements) {
        ExpandElementBounds(child, groupMatrix, minX, minY, maxX, maxY, depth + 1);
      }
      return;
    }
    default:
      return;
  }
  Point corners[4] = {{ax, ay}, {bx, ay}, {ax, by}, {bx, by}};
  for (const auto& corner : corners) {
    auto mapped = combined.mapPoint(corner);
    minX = std::min(minX, mapped.x);
    minY = std::min(minY, mapped.y);
    maxX = std::max(maxX, mapped.x);
    maxY = std::max(maxY, mapped.y);
  }
}

void HTMLWriter::collectMaskBounds(const Layer* layer, const Matrix& parent, float& minX,
                                   float& minY, float& maxX, float& maxY) {
  RecursionGuard guard(_ctx);
  if (guard.overflowed()) {
    return;
  }
  Matrix combined = parent * BuildLayerMatrix(layer);
  for (auto* e : layer->contents) {
    ExpandElementBounds(e, combined, minX, minY, maxX, maxY, 0);
  }
  for (auto* child : layer->children) {
    // Keep the bounds in sync with writeMaskGeometry, which skips invisible subtrees.
    if (!child->visible) {
      continue;
    }
    collectMaskBounds(child, combined, minX, minY, maxX, maxY);
  }
  if (layer->composition != nullptr) {
    for (auto* compLayer : layer->composition->layers) {
      collectMaskBounds(compLayer, combined, minX, minY, maxX, maxY);
    }
  }
}

void HTMLWriter::writeMaskElements(HTMLBuilder& out, const std::vector<Element*>& elements,
                                   const Matrix& combined, MaskType type, float inheritedAlpha,
                                   float inheritedFillOpacity, const std::string& inheritedFillAttr,
                                   int& gradientIndex, int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  std::string tr = combined.isIdentity() ? "" : MatrixToCSS(combined);

  const Fill* fill = nullptr;
  for (auto* element : elements) {
    if (element->nodeType() == NodeType::Fill) {
      fill = static_cast<const Fill*>(element);
      break;
    }
  }
  // A list without a Fill of its own keeps the paint of the enclosing list. The layer entry point
  // passes an empty attribute, which resolves to the opaque default.
  float fillOpacity = inheritedFillOpacity;
  std::string fillAttr = inheritedFillAttr.empty() ? "white" : inheritedFillAttr;
  if (fill != nullptr) {
    fillOpacity = inheritedAlpha * fill->alpha;
    auto* source = fill->color;
    if (source != nullptr && source->nodeType() == NodeType::SolidColor) {
      auto* solid = static_cast<const SolidColor*>(source);
      fillAttr = type == MaskType::Alpha ? "white" : ColorToSVGHex(solid->color);
      fillOpacity *= solid->color.alpha;
    } else if (source != nullptr && (source->nodeType() == NodeType::LinearGradient ||
                                     source->nodeType() == NodeType::RadialGradient)) {
      std::string gradientId = "g" + std::to_string(gradientIndex++);
      out.openTag("defs");
      out.closeTagStart();
      if (source->nodeType() == NodeType::LinearGradient) {
        auto* gradient = static_cast<const LinearGradient*>(source);
        out.openTag("linearGradient");
        out.addAttr("id", gradientId);
        out.addAttr("x1", CssFloatToString(gradient->startPoint.x));
        out.addAttr("y1", CssFloatToString(gradient->startPoint.y));
        out.addAttr("x2", CssFloatToString(gradient->endPoint.x));
        out.addAttr("y2", CssFloatToString(gradient->endPoint.y));
        out.addAttr("gradientUnits",
                    gradient->fitsToGeometry ? "objectBoundingBox" : "userSpaceOnUse");
        if (!gradient->matrix.isIdentity()) {
          out.addAttr("gradientTransform", MatrixToCSS(gradient->matrix));
        }
        out.closeTagStart();
        for (auto* stop : gradient->colorStops) {
          out.openTag("stop");
          out.addAttr("offset", CssFloatToString(stop->offset));
          out.addAttr("stop-color", type == MaskType::Alpha ? "white" : ColorToSVGHex(stop->color));
          if (stop->color.alpha < 1.0f) {
            out.addAttr("stop-opacity", CssFloatToString(stop->color.alpha));
          }
          out.closeTagSelfClosing();
        }
        out.closeTag();
      } else {
        auto* gradient = static_cast<const RadialGradient*>(source);
        out.openTag("radialGradient");
        out.addAttr("id", gradientId);
        out.addAttr("cx", CssFloatToString(gradient->center.x));
        out.addAttr("cy", CssFloatToString(gradient->center.y));
        out.addAttr("r", CssFloatToString(gradient->radius));
        out.addAttr("gradientUnits",
                    gradient->fitsToGeometry ? "objectBoundingBox" : "userSpaceOnUse");
        if (!gradient->matrix.isIdentity()) {
          out.addAttr("gradientTransform", MatrixToCSS(gradient->matrix));
        }
        out.closeTagStart();
        for (auto* stop : gradient->colorStops) {
          out.openTag("stop");
          out.addAttr("offset", CssFloatToString(stop->offset));
          out.addAttr("stop-color", type == MaskType::Alpha ? "white" : ColorToSVGHex(stop->color));
          if (stop->color.alpha < 1.0f) {
            out.addAttr("stop-opacity", CssFloatToString(stop->color.alpha));
          }
          out.closeTagSelfClosing();
        }
        out.closeTag();
      }
      out.closeTag();
      fillAttr = "url(#" + gradientId + ")";
    }
  }
  // Alpha masks still need the source alpha (including gradient-stop alpha), but their RGB can
  // stay white. Luminance masks consume both the resolved source color and alpha.
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::Rectangle) {
      auto rect = static_cast<const Rectangle*>(e);
      // Use renderPosition/renderSize so that Rectangle instances authored as
      // <Rectangle width="W" height="H"/> (which leave the intrinsic `size`
      // member at its default {0,0}) are emitted with their layout-resolved
      // geometry; otherwise the mask rect degenerates to width=0/height=0 and
      // the masked layer becomes fully transparent. Matches HTMLWriterShape's
      // handling of the same element.
      auto pos = rect->renderPosition();
      auto sz = rect->renderSize();
      auto radii = rect->resolvedRoundness();
      if (!IsUniformRoundness(radii)) {
        PathData pathData = PathDataFromSVGString("");
        GeometryOverrides overrides = {};
        overrides.hasPosition = true;
        overrides.position = pos;
        overrides.hasSize = true;
        overrides.width = sz.width;
        overrides.height = sz.height;
        overrides.hasRoundness = true;
        overrides.roundness = radii;
        GeoToPathData(e, NodeType::Rectangle, pathData, &overrides);
        out.openTag("path");
        if (!tr.empty()) {
          out.addAttr("transform", tr);
        }
        out.addAttr("d", PathDataToSVGString(pathData));
        out.addAttr("fill", fillAttr);
        if (fillOpacity < 1.0f) {
          out.addAttr("fill-opacity", CssFloatToString(fillOpacity));
        }
        out.closeTagSelfClosing();
        continue;
      }
      out.openTag("rect");
      if (!tr.empty()) {
        out.addAttr("transform", tr);
      }
      float x = pos.x - sz.width / 2;
      float y = pos.y - sz.height / 2;
      if (!FloatNearlyZero(x)) {
        out.addAttr("x", CssFloatToString(x));
      }
      if (!FloatNearlyZero(y)) {
        out.addAttr("y", CssFloatToString(y));
      }
      out.addAttr("width", CssFloatToString(sz.width));
      out.addAttr("height", CssFloatToString(sz.height));
      if (radii[0] > 0) {
        out.addAttr("rx", CssFloatToString(radii[0]));
      }
      out.addAttr("fill", fillAttr);
      if (fillOpacity < 1.0f) {
        out.addAttr("fill-opacity", CssFloatToString(fillOpacity));
      }
      out.closeTagSelfClosing();
    } else if (e->nodeType() == NodeType::Ellipse) {
      auto el = static_cast<const Ellipse*>(e);
      auto pos = _ctx->animationsActive ? el->renderPosition() : el->position;
      auto sz = _ctx->animationsActive ? el->renderSize() : el->size;
      out.openTag("ellipse");
      if (!tr.empty()) {
        out.addAttr("transform", tr);
      }
      out.addAttr("cx", CssFloatToString(pos.x));
      out.addAttr("cy", CssFloatToString(pos.y));
      out.addAttr("rx", CssFloatToString(sz.width / 2));
      out.addAttr("ry", CssFloatToString(sz.height / 2));
      out.addAttr("fill", fillAttr);
      if (fillOpacity < 1.0f) {
        out.addAttr("fill-opacity", CssFloatToString(fillOpacity));
      }
      out.closeTagSelfClosing();
    } else if (e->nodeType() == NodeType::Path) {
      auto p = static_cast<const Path*>(e);
      std::string d = GetPathSVGString(p);
      if (!d.empty()) {
        out.openTag("path");
        if (_ctx->animation.maskPaths.count(p) > 0) {
          // Animated mask geometry needs a target for its CSS keyframes. One mask source can render
          // once per Composition mount, and every copy needs its own id: a repeated id would make
          // all instances share the first copy's keyframes and timing.
          auto idIt = _ctx->animation.elementIds.find(p);
          if (idIt != _ctx->animation.elementIds.end()) {
            const std::string& base = idIt->second;
            size_t use = _ctx->animation.maskPathUseCount[p]++;
            std::string pathId = use == 0 ? base : base + "__" + std::to_string(use);
            out.addAttr("id", pathId);
            _ctx->animation.maskPathIds[{p, _ctx->animation.scope}] = pathId;
          }
        }
        if (!tr.empty()) {
          out.addAttr("transform", tr);
        }
        out.addAttr("d", d);
        out.addAttr("fill", fillAttr);
        if (fillOpacity < 1.0f) {
          out.addAttr("fill-opacity", CssFloatToString(fillOpacity));
        }
        out.closeTagSelfClosing();
      }
    } else if (e->nodeType() == NodeType::Polystar) {
      auto ps = static_cast<const Polystar*>(e);
      std::string d = BuildPolystarPath(ps);
      if (!d.empty()) {
        out.openTag("path");
        if (!tr.empty()) {
          out.addAttr("transform", tr);
        }
        out.addAttr("d", d);
        out.addAttr("fill", fillAttr);
        if (fillOpacity < 1.0f) {
          out.addAttr("fill-opacity", CssFloatToString(fillOpacity));
        }
        out.closeTagSelfClosing();
      }
    } else if (e->nodeType() == NodeType::Group) {
      // Groups wrap mask shapes in the common authored form
      // (<Group><Rectangle/><Fill/></Group>); fold the group matrix and recurse so the geometry
      // reaches the mask SVG. Text and Image contents stay unsupported here — the mask SVG has
      // no font or raster pipeline — and are dropped like any other unrecognized element.
      auto group = static_cast<const Group*>(e);
      writeMaskElements(out, group->elements, combined * BuildGroupMatrix(group), type,
                        inheritedAlpha * group->alpha, fillOpacity, fillAttr, gradientIndex,
                        depth + 1);
    }
  }
}

void HTMLWriter::writeMaskGeometry(HTMLBuilder& out, const Layer* layer, const Matrix& parent,
                                   MaskType type, float inheritedAlpha, int& gradientIndex) {
  RecursionGuard guard(_ctx);
  if (guard.overflowed()) {
    return;
  }
  Matrix combined = parent * BuildLayerMatrix(layer);
  float layerAlpha = inheritedAlpha * layer->alpha;
  writeMaskElements(out, layer->contents, combined, type, layerAlpha, layerAlpha, "", gradientIndex,
                    0);
  for (auto* child : layer->children) {
    // tgfx skips invisible layers together with their subtree when it draws the mask, while the
    // mask root itself is forced visible (LayerBuilder::resolvePendingMasks). Mirror that here:
    // the root reaches this function without a visibility check, children do not.
    if (!child->visible) {
      continue;
    }
    writeMaskGeometry(out, child, combined, type, layerAlpha, gradientIndex);
  }
  if (layer->composition != nullptr) {
    for (auto* compLayer : layer->composition->layers) {
      writeMaskGeometry(out, compLayer, combined, type, layerAlpha, gradientIndex);
    }
  }
}

std::string HTMLWriter::writeClipDef(const Layer* mask) {
  std::string id = _ctx->nextId("clip");
  _defs->openTag("clipPath");
  _defs->addAttr("id", id);
  _defs->closeTagStart();
  writeClipContent(*_defs, mask, {});
  _defs->closeTag();
  return id;
}

void HTMLWriter::writeClipContent(HTMLBuilder& out, const Layer* layer, const Matrix& parent) {
  // Depth-limit the clip-content descent. The sibling recursive paths writeLayer,
  // writeGroup, writeComposition and writeElements each acquire a RecursionGuard; this
  // one used to be the only recursive entry point without one, so a crafted mask graph
  // deeper than MAX_RECURSION_DEPTH would overflow the stack here.
  RecursionGuard guard(_ctx);
  if (guard.overflowed()) {
    return;
  }
  Matrix combined = parent * BuildLayerMatrix(layer);
  std::string tr = combined.isIdentity() ? "" : MatrixToCSS(combined);
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Path) {
      auto p = static_cast<const Path*>(e);
      std::string d = GetPathSVGString(p);
      if (!d.empty()) {
        out.openTag("path");
        if (!tr.empty()) {
          out.addAttr("transform", tr);
        }
        out.addAttr("d", d);
        out.closeTagSelfClosing();
      }
    } else if (e->nodeType() == NodeType::Rectangle) {
      auto r = static_cast<const Rectangle*>(e);
      auto radii = r->resolvedRoundness();
      if (!IsUniformRoundness(radii)) {
        PathData pathData = PathDataFromSVGString("");
        GeometryOverrides overrides = {};
        overrides.hasPosition = true;
        overrides.position = r->position;
        overrides.hasSize = true;
        overrides.width = r->size.width;
        overrides.height = r->size.height;
        overrides.hasRoundness = true;
        overrides.roundness = radii;
        GeoToPathData(e, NodeType::Rectangle, pathData, &overrides);
        out.openTag("path");
        if (!tr.empty()) {
          out.addAttr("transform", tr);
        }
        out.addAttr("d", PathDataToSVGString(pathData));
        out.closeTagSelfClosing();
        continue;
      }
      out.openTag("rect");
      if (!tr.empty()) {
        out.addAttr("transform", tr);
      }
      float x = r->position.x - r->size.width / 2;
      float y = r->position.y - r->size.height / 2;
      if (!FloatNearlyZero(x)) {
        out.addAttr("x", CssFloatToString(x));
      }
      if (!FloatNearlyZero(y)) {
        out.addAttr("y", CssFloatToString(y));
      }
      out.addAttr("width", CssFloatToString(r->size.width));
      out.addAttr("height", CssFloatToString(r->size.height));
      if (radii[0] > 0) {
        out.addAttr("rx", CssFloatToString(radii[0]));
      }
      out.closeTagSelfClosing();
    } else if (e->nodeType() == NodeType::Ellipse) {
      auto el = static_cast<const Ellipse*>(e);

      out.openTag("ellipse");
      if (!tr.empty()) {
        out.addAttr("transform", tr);
      }
      out.addAttr("cx", CssFloatToString(el->position.x));
      out.addAttr("cy", CssFloatToString(el->position.y));
      out.addAttr("rx", CssFloatToString(el->size.width / 2));
      out.addAttr("ry", CssFloatToString(el->size.height / 2));
      out.closeTagSelfClosing();
    } else if (e->nodeType() == NodeType::Polystar) {
      auto ps = static_cast<const Polystar*>(e);
      std::string d = BuildPolystarPath(ps);
      if (!d.empty()) {
        out.openTag("path");
        if (!tr.empty()) {
          out.addAttr("transform", tr);
        }
        out.addAttr("d", d);
        out.closeTagSelfClosing();
      }
    }
  }
  for (auto* child : layer->children) {
    writeClipContent(out, child, combined);
  }
  if (layer->composition != nullptr) {
    for (auto* compLayer : layer->composition->layers) {
      writeClipContent(out, compLayer, combined);
    }
  }
}

}  // namespace pagx
