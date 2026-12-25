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

#include "pagx/SVGExporter.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/LayoutContext.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LayerStyle.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LinearGradient.h"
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
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGDocumentComposite.h"
#include "pagx/svg/SVGDocumentEffectPlan.h"
#include "pagx/svg/SVGDocumentEmitter.h"
#include "pagx/svg/SVGDocumentSceneRuntime.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGNativeTrim.h"
#include "pagx/svg/SVGNoiseUtils.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTextureFilterUtils.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/types/Rect.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextPaintUtils.h"
#include "pagx/utils/TextPathUtils.h"
#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/utils/TextureFilterUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/vectors/ImagePattern.h"

namespace pagx {

using pag::FloatNearlyEqual;
using pag::FloatNearlyZero;
using SVGBuilder = XMLBuilder;

static bool ShouldFailSvgFileStage(const char* stage) {
  const char* value = std::getenv("PAGX_SVG_FAIL_STAGE");
  return value != nullptr && std::string(value) == stage;
}

// SVGBuilder is provided by pagx/xml/XMLBuilder.h (aliased above as SVGBuilder = XMLBuilder)

//==============================================================================
// Utility types and static helpers
//==============================================================================

// Joins floats formatted via FloatToString with a single-character separator. Used
// for matrix(a b c d e f), feColorMatrix values, and shadow color rows where the
// repeated `result += FloatToString(...); result += sep;` pattern obscured intent.
static std::string JoinFloats(const float* values, size_t count, char separator) {
  std::string result;
  if (count == 0) {
    return result;
  }
  result.reserve(count * 12);
  for (size_t i = 0; i < count; i++) {
    if (i > 0) {
      result += separator;
    }
    result += FloatToString(values[i]);
  }
  return result;
}

// Returns only the RGB hex string (#RRGGBB). Alpha is handled separately via
// fill-opacity/stroke-opacity attributes, following standard SVG practice.
static std::string ColorToSVGString(const Color& color) {
  int r = std::clamp(static_cast<int>(std::round(color.red * 255.0f)), 0, 255);
  int g = std::clamp(static_cast<int>(std::round(color.green * 255.0f)), 0, 255);
  int b = std::clamp(static_cast<int>(std::round(color.blue * 255.0f)), 0, 255);
  char buf[8];
  snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
  return buf;
}

static bool IsTextureFilterNode(const LayerFilter* filter) {
  return filter != nullptr && filter->nodeType() == NodeType::TextureFilter;
}

// Emits a CSS color(display-p3 ...) value. Only used when the color source has
// Display P3 color space values; sRGB colors use the standard #RRGGBB format.
static std::string ColorToDisplayP3String(const Color& color) {
  float channels[3] = {color.red, color.green, color.blue};
  return "color(display-p3 " + JoinFloats(channels, 3, ' ') + ")";
}

static bool HasExplicitLayerDimension(float value) {
  return std::isfinite(value) && value >= 0.0f;
}

static bool HasExplicitLayerSize(const Layer* layer) {
  return layer != nullptr &&
         (HasExplicitLayerDimension(layer->width) || HasExplicitLayerDimension(layer->height));
}

// Owns the layout products of one export. Installing the blocks before layout keeps the authored
// document untouched, and the destructor always detaches them so no later consumer sees a dangling
// pointer.
struct SVGLayoutOwnership {
  std::unordered_map<LayoutNode*, LayoutNode::LayoutOutputs> layoutOutputs = {};
  std::unordered_map<Text*, Text::TextOutputs> textOutputs = {};
  // Export-owned layout shapes into its own glyph storage so the authored Text keeps the glyphs
  // the host already rendered from.
  std::vector<std::unique_ptr<Text::GlyphData>> glyphStorage = {};
  // The document-level flag follows the layout products: a document whose nodes were never
  // written must stay "not laid out" so a later consumer re-measures instead of reading NaN.
  std::vector<std::pair<PAGXDocument*, bool>> claimedDocuments = {};
  // Layout rewrites the document's font config from the export options; the authored document
  // must keep its own config after this export scope ends.
  std::vector<std::pair<PAGXDocument*, FontConfig>> claimedFontConfigs = {};

  ~SVGLayoutOwnership() {
    clear();
  }

  void install(PAGXDocument* document, std::unordered_set<const PAGXDocument*>* visited) {
    if (document == nullptr || visited == nullptr || !visited->insert(document).second) {
      return;
    }
    claimedDocuments.emplace_back(document, document->isLayoutApplied());
    claimedFontConfigs.emplace_back(document, document->fontConfig());
    for (auto& node : document->nodes) {
      if (node == nullptr) {
        continue;
      }
      auto* layoutNode = layoutNodeOf(node.get());
      if (layoutNode != nullptr) {
        auto& block = layoutOutputs[layoutNode];
        layoutNode->setLayoutOutputs(&block);
      }
      if (node->nodeType() == NodeType::Text) {
        auto* text = static_cast<Text*>(node.get());
        auto& block = textOutputs[text];
        glyphStorage.emplace_back(new Text::GlyphData());
        block.glyphData = glyphStorage.back().get();
        text->setTextOutputs(&block);
      }
    }
    for (auto& node : document->nodes) {
      if (node == nullptr || node->nodeType() != NodeType::Layer) {
        continue;
      }
      auto* layer = static_cast<Layer*>(node.get());
      if (layer->externalDoc != nullptr) {
        install(layer->externalDoc.get(), visited);
      }
    }
  }

  void clear() {
    for (auto& entry : layoutOutputs) {
      entry.first->setLayoutOutputs(nullptr);
    }
    for (auto& entry : textOutputs) {
      entry.first->setTextOutputs(nullptr);
    }
    layoutOutputs.clear();
    textOutputs.clear();
    glyphStorage.clear();
    for (auto& entry : claimedDocuments) {
      entry.first->setLayoutApplied(entry.second);
    }
    claimedDocuments.clear();
    for (auto& entry : claimedFontConfigs) {
      entry.first->fontConfig() = entry.second;
    }
    claimedFontConfigs.clear();
  }

  static LayoutNode* layoutNodeOf(Node* node) {
    if (node == nullptr) {
      return nullptr;
    }
    if (node->nodeType() == NodeType::Layer) {
      return static_cast<Layer*>(node);
    }
    switch (node->nodeType()) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Polystar:
      case NodeType::Text:
      case NodeType::TextPath:
      case NodeType::Group:
      case NodeType::TextBox:
        return LayoutNode::AsLayoutNode(static_cast<Element*>(node));
      default:
        return nullptr;
    }
  }
};

// feGaussianBlur stdDeviation string: one value when blurX == blurY, otherwise two.
// Compare via the formatted strings so ULP-level differences from upstream transform
// scaling don't emit redundant anisotropic stdDeviation that browsers would honour.
static std::string FormatBlurStdDev(float blurX, float blurY) {
  std::string xStr = FloatToString(blurX);
  std::string yStr = FloatToString(blurY);
  if (xStr == yStr) {
    return xStr;
  }
  std::string stdDev = std::move(xStr);
  stdDev += " ";
  stdDev += yStr;
  return stdDev;
}

static std::string MatrixToSVGTransform(const Matrix& matrix) {
  if (matrix.isIdentity()) {
    return {};
  }
  // SVG matrix(a b c d e f) matches the 2D affine matrix:
  // [a c e]   [scaleX skewX  transX]
  // [b d f] = [skewY  scaleY transY]
  // [0 0 1]   [0      0      1     ]
  float values[6] = {matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
  return "matrix(" + JoinFloats(values, 6, ' ') + ")";
}

static bool IsImageBudgetFailure(const std::string& reason) {
  return reason.find("budget") != std::string::npos ||
         reason.find("maxEncodedBytes") != std::string::npos ||
         reason.find("consumer allocation limits") != std::string::npos;
}

static std::string GetImageHref(const Image* image, SVGDocumentSceneRuntime* sceneRuntime,
                                const std::string& instancePath, SVGExportBudget* budget = nullptr,
                                bool* mimeRecognized = nullptr,
                                ImageConsumer consumer = ImageConsumer::ImagePattern,
                                tgfx::Context* context = nullptr, int* outWidth = nullptr,
                                int* outHeight = nullptr, std::string* failureReason = nullptr) {
  if (image == nullptr) {
    return {};
  }
  ImageResourceLimits limits = {};
  if (budget != nullptr) {
    limits.maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
    limits.maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
    limits.maxPixelBytes = limits.maxPixels > std::numeric_limits<size_t>::max() / 4
                               ? std::numeric_limits<size_t>::max()
                               : limits.maxPixels * 4;
  }
  // Every consumer selects, decodes and measures the image once here, so the emitted href and the
  // dimensions that drive the placement always describe the same bytes.
  std::shared_ptr<const ResourceResult> result = nullptr;
  if (sceneRuntime != nullptr) {
    result = sceneRuntime->resolveImage(image, consumer, limits, context, instancePath);
  } else {
    result =
        std::make_shared<ResourceResult>(ResolveImageResource(image, consumer, limits, context));
  }
  if (failureReason != nullptr) {
    *failureReason = result->reason;
  }
  if (mimeRecognized != nullptr) {
    *mimeRecognized = IsSupportedImageMime(result->mimeType.c_str());
  }
  if (result->state != ResourceState::Ready || result->encodedData == nullptr ||
      result->encodedData->size() == 0) {
    if (budget != nullptr && IsImageBudgetFailure(result->reason)) {
      if (result->encodedData != nullptr && result->encodedData->size() > limits.maxEncodedBytes) {
        budget->consume(SVGBudgetKind::EncodedBytes, result->encodedData->size(), instancePath,
                        image);
      } else if (!budget->failed()) {
        budget->reject("budget exceeded: " + result->reason, instancePath, image);
      }
      if (failureReason != nullptr && budget->failed()) {
        *failureReason = budget->failureReason();
      }
    }
    return {};
  }
  if (budget != nullptr &&
      !budget->consume(SVGBudgetKind::EncodedBytes, result->encodedData->size())) {
    return {};
  }
  if (outWidth != nullptr) {
    *outWidth = result->width;
  }
  if (outHeight != nullptr) {
    *outHeight = result->height;
  }
  std::string href = "data:";
  href += result->mimeType.empty() ? "application/octet-stream" : result->mimeType;
  href += ";base64,";
  href += Base64Encode(result->encodedData->bytes(), result->encodedData->size());
  return href;
}

static std::string BuildLayerTransform(const Layer* layer) {
  Matrix m = BuildLayerMatrix(layer);
  return MatrixToSVGTransform(m);
}

// True when the layer must be composited as a whole before its alpha is applied: a filter, a layer
// style, a blend mode and a pixel mask all consume the composited result, so folding alpha into
// each child would apply the effect before the group alpha instead of after it.
// True when any authored node in the subtree owns an animation binding. Layer-level channels are
// handled separately; gradient stops, painters and nested groups can animate without making the
// layer itself an animation host, and baking such a layer would freeze them.
static bool HasNodeBindings(const SVGAnimationWriter& writer, const SVGAnimationPlan* plan,
                            const std::string* scope, const Node* node) {
  if (node == nullptr) {
    return false;
  }
  const bool scoped = plan != nullptr && scope != nullptr && !scope->empty();
  if (scoped ? plan->BindingsFor(*scope, node) != nullptr : writer.BindingsFor(node) != nullptr) {
    return true;
  }
  switch (node->nodeType()) {
    case NodeType::Layer: {
      const auto* layer = static_cast<const Layer*>(node);
      if (HasNodeBindings(writer, plan, scope, layer->mask)) {
        return true;
      }
      for (const auto* element : layer->contents) {
        if (HasNodeBindings(writer, plan, scope, element)) {
          return true;
        }
      }
      for (const auto* child : layer->children) {
        if (HasNodeBindings(writer, plan, scope, child)) {
          return true;
        }
      }
      if (layer->composition != nullptr) {
        for (const auto* compLayer : layer->composition->layers) {
          if (HasNodeBindings(writer, plan, scope, compLayer)) {
            return true;
          }
        }
      }
      return false;
    }
    case NodeType::Group:
    case NodeType::TextBox: {
      for (const auto* element : static_cast<const Group*>(node)->elements) {
        if (HasNodeBindings(writer, plan, scope, element)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Fill:
      return HasNodeBindings(writer, plan, scope, static_cast<const Fill*>(node)->color);
    case NodeType::Stroke:
      return HasNodeBindings(writer, plan, scope, static_cast<const Stroke*>(node)->color);
    case NodeType::ImagePattern:
      return scoped ? plan->BindingsFor(*scope, node) != nullptr
                    : writer.BindingsFor(node) != nullptr;
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      for (const auto* stop : static_cast<const Gradient*>(node)->colorStops) {
        if (HasNodeBindings(writer, plan, scope, stop)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Text: {
      for (const auto* run : static_cast<const Text*>(node)->glyphRuns) {
        if (HasNodeBindings(writer, plan, scope, run)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextModifier: {
      for (const auto* selector : static_cast<const TextModifier*>(node)->selectors) {
        if (HasNodeBindings(writer, plan, scope, selector)) {
          return true;
        }
      }
      return false;
    }
    default:
      return false;
  }
}

static bool HasNodeAnimation(const SVGAnimationWriter& writer, const Node* node) {
  return HasNodeBindings(writer, nullptr, nullptr, node);
}

static bool HasNodeAnimationInScope(const SVGAnimationWriter& writer, const SVGAnimationPlan* plan,
                                    const std::string& scope, const Node* node) {
  return HasNodeBindings(writer, plan, &scope, node);
}

// Layers inside a Composition bind under the owning layer's `/composition` instance scope.
static bool HasNestedCompositionAnimation(const SVGAnimationWriter& writer,
                                          const SVGAnimationPlan* plan,
                                          const std::string& layerPath, const Layer* layer) {
  if (layer == nullptr || plan == nullptr || layerPath.empty()) {
    return false;
  }
  if (layer->composition != nullptr) {
    const auto compositionScope = layerPath + "/composition";
    for (size_t index = 0; index < layer->composition->layers.size(); ++index) {
      const auto* compLayer = layer->composition->layers[index];
      if (compLayer == nullptr) {
        continue;
      }
      if (HasNodeAnimationInScope(writer, plan, compositionScope, compLayer)) {
        return true;
      }
      const auto compPath = compositionScope + "/layer[" + std::to_string(index) + "]";
      if (HasNestedCompositionAnimation(writer, plan, compPath, compLayer)) {
        return true;
      }
    }
  }
  for (size_t index = 0; index < layer->children.size(); ++index) {
    const auto* child = layer->children[index];
    if (child == nullptr) {
      continue;
    }
    const auto childPath = layerPath + "/layer[" + std::to_string(index) + "]";
    if (HasNestedCompositionAnimation(writer, plan, childPath, child)) {
      return true;
    }
  }
  return false;
}

// A folded transform is written onto the emitted elements, where an animated transform channel
// replaces rather than composes with it. Bodies with any binding keep their wrapper <g>.
static bool LayerBodyIsAnimated(const SVGAnimationWriter& writer, const Layer* layer) {
  return writer.HasLayerAnimates(layer) || HasNodeAnimation(writer, layer);
}

// A nested <svg> is its own SMIL time container, so a root pause/seek would not reach animations
// hosted inside it. Alpha and visibility on the layer itself keep the documented viewport host;
// transform, filter and descendant animations must stay in the root time container.
static bool LayerOwnChannelNeedsRootClock(const SVGAnimationWriter& writer, const Layer* layer) {
  const auto* bindings = writer.BindingsFor(layer);
  if (bindings == nullptr) {
    return false;
  }
  for (const auto& binding : *bindings) {
    if (binding.channel == nullptr) {
      continue;
    }
    const auto& name = binding.channel->name;
    if (name == "alpha" || name == "visibility") {
      continue;
    }
    return true;
  }
  return false;
}

static bool LayerContentHasAnimation(const SVGAnimationWriter& writer, const Layer* layer) {
  for (const auto* element : layer->contents) {
    if (HasNodeAnimation(writer, element)) {
      return true;
    }
  }
  for (const auto* child : layer->children) {
    if (HasNodeAnimation(writer, child)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    for (const auto* compLayer : layer->composition->layers) {
      if (HasNodeAnimation(writer, compLayer)) {
        return true;
      }
    }
  }
  return false;
}

// Inverse of a 2D affine matrix; identity when the matrix is singular.
static Matrix InvertAffineMatrix(const Matrix& matrix) {
  float determinant = matrix.a * matrix.d - matrix.b * matrix.c;
  if (std::fabs(determinant) < 1e-9f) {
    return Matrix::Identity();
  }
  float inverse = 1.0f / determinant;
  Matrix result = {};
  result.a = matrix.d * inverse;
  result.b = -matrix.b * inverse;
  result.c = -matrix.c * inverse;
  result.d = matrix.a * inverse;
  result.tx = -(result.a * matrix.tx + result.c * matrix.ty);
  result.ty = -(result.b * matrix.tx + result.d * matrix.ty);
  return result;
}

// Real face axes agreed on by every reachable Text that uses one embedded Font. Each axis stays
// unresolved when those Texts disagree so the @font-face rule never claims a false descriptor.
struct FontFaceDescriptor {
  bool hasWeight = false;
  int weight = 400;
  bool hasItalic = false;
  bool italic = false;
};

//==============================================================================
// SVGWriterContext - shared state across SVGWriter instances
//==============================================================================

class SVGLayerPathScope {
 public:
  SVGLayerPathScope(std::string* value, const std::string& path)
      : value(value), previous(std::move(*value)) {
    *value = path;
  }

  ~SVGLayerPathScope() {
    *value = std::move(previous);
  }

 private:
  std::string* value = nullptr;
  std::string previous = {};
};

class SVGWriterContext {
 public:
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  std::shared_ptr<SVGBuilder::Budget> xmlBudget = nullptr;
  std::unique_ptr<SVGDocumentSceneRuntime> sceneRuntime = nullptr;
  std::shared_ptr<const SVGDocumentSceneFrame> sceneFrame = nullptr;
  std::string instancePath = "root";

  // A generated id must never shadow an id the document itself uses, otherwise a later reference
  // (an author `grad0`, a mask suffix, a repeated composition instance) resolves to the wrong node.
  std::string generateId(const std::string& prefix) {
    for (;;) {
      auto candidate = prefix + std::to_string(nextDefId++);
      if (reservedIds.count(candidate) == 0 && usedIds.insert(candidate).second) {
        return candidate;
      }
    }
  }

  // Returns a legal id derived from `desired`, suffixing it when already taken. The first
  // occurrence of an authored legal id keeps its name; repeated composition instances get `_1`,
  // `_2`... . An illegal XML name cannot be a public SVG anchor and becomes a short allocator id.
  std::string uniqueId(const std::string& desired) {
    if (desired.empty()) {
      return {};
    }
    if (!IsValidSVGId(desired)) {
      return generateId("id");
    }
    if (usedIds.insert(desired).second) {
      return desired;
    }
    for (int suffix = 1;; ++suffix) {
      auto candidate = desired + "_" + std::to_string(suffix);
      if (reservedIds.count(candidate) == 0 && usedIds.insert(candidate).second) {
        return candidate;
      }
    }
  }

  // Returns a legal def id derived from `desired` without taking any authored id. An illegal
  // source name cannot be referenced and falls back to a short allocator id under `fallbackPrefix`.
  std::string uniqueDefinitionId(const std::string& desired, const char* fallbackPrefix = "def") {
    if (desired.empty()) {
      return {};
    }
    if (!IsValidSVGId(desired)) {
      return generateId(fallbackPrefix != nullptr ? fallbackPrefix : "def");
    }
    if (reservedIds.count(desired) == 0 && usedIds.insert(desired).second) {
      return desired;
    }
    for (int suffix = 1;; ++suffix) {
      auto candidate = desired + "_" + std::to_string(suffix);
      if (reservedIds.count(candidate) == 0 && usedIds.insert(candidate).second) {
        return candidate;
      }
    }
  }

  // Ordinary output nodes keep legal authored ids as public anchors. Illegal XML names are omitted
  // because no SVG reference targets them and readback allocates fresh internal target ids.
  std::string layerOutputId(const std::string& desired) {
    if (desired.empty() || !IsValidSVGId(desired)) {
      return {};
    }
    return uniqueId(desired);
  }

  // Ids the document already claims, collected once before any output is written.
  std::unordered_set<std::string> reservedIds = {};
  // Ids already emitted in this document.
  std::unordered_set<std::string> usedIds = {};

  // Font* → Woff2FontResult mapping. Populated by SVGExporter::ToSVG's pre-processing pass for
  // every embedded vector Font resource. The document emitter checks this mapping to decide
  // whether to render Text via the WOFF2 <text> path or fall back to the SVG <path> outline path.
  // The relativeUrl field stores a `data:font/woff2;base64,...` URI so each SVG is self-contained.
  // `woff2FontOrder` records the registration order so @font-face rules are emitted
  // deterministically across runs — iterating the unordered_map directly would expose pointer-hash
  // ordering which varies with ASLR and breaks byte-stable SVG diffs.
  std::unordered_map<const Font*, Woff2FontResult> woff2Fonts = {};
  std::vector<const Font*> woff2FontOrder = {};
  // Font* → real face weight/slant agreed on by its reachable Texts, emitted as @font-face
  // descriptors while walking woff2FontOrder.
  std::unordered_map<const Font*, FontFaceDescriptor> woff2FontFaceDescriptors = {};

  // Layer → owning parent layer mapping. Built lazily once per export by ensureLayerParentMap
  // walking the document tree, and used by writeMaskDef/writeClipPathDef to detect when a mask
  // reference crosses a parent boundary. Cross-parent references surface a warning so consumers
  // see the divergence between SVG mask placement (mask->matrix only) and the PAGX renderer's
  // mask->getRelativeMatrix3D(owner) — emission itself is preserved so cross-parent owners are
  // not silently dropped.

  // Layers referenced as another layer's mask. They are drawn only into the mask definition, so
  // every body path must skip them; a mask authored under a different parent would otherwise be
  // painted again as ordinary content. Imported documents keep them visible=true, so the
  // visibility check in writeLayer cannot identify them.
  std::unordered_set<const Layer*> maskOwners = {};
  bool maskOwnersReady = false;

  // (mask layer, MaskType) → def-id cache. A single mask Layer can be referenced by many owners
  // (PAGX allows it explicitly), and without this cache `<mask>` / `<clipPath>` definitions get
  // re-emitted into <defs> on every reference, producing duplicate `id` values with undefined
  // browser behaviour. The MaskType axis matters because the three values map to materially
  // different SVG output: Alpha and Luminance both emit `<mask>` but differ in `mask-type`
  // (alpha uses the alpha channel; luminance uses brightness, the SVG default), while Contour
  // emits `<clipPath>` (geometry-only inside/outside test). Without keying on MaskType, the
  // second reference for a layer used in two roles would silently inherit the first role's def
  // — a luminance owner would render an alpha mask, a contour owner would receive a path mask
  // — with no warning. The cache fast-paths every subsequent reference: same Layer + same
  // MaskType reuses the original def-id and skips the second emission entirely.
  struct MaskDefKey {
    const Layer* layer;
    MaskType maskType;
    // The coordinate space the mask body is placed in: the owner's parent. Two owners in different
    // parents need different defs for the same mask layer, because the relative matrix differs.
    std::string space;
    std::string instancePath;
    bool operator==(const MaskDefKey& other) const {
      return layer == other.layer && maskType == other.maskType && space == other.space &&
             instancePath == other.instancePath;
    }
  };
  struct MaskDefKeyHash {
    size_t operator()(const MaskDefKey& k) const noexcept {
      return std::hash<const Layer*>{}(k.layer) ^ (static_cast<size_t>(k.maskType) << 1) ^
             (std::hash<std::string>{}(k.space) << 3) ^
             (std::hash<std::string>{}(k.instancePath) << 5);
    }
  };
  std::unordered_map<MaskDefKey, std::string, MaskDefKeyHash> emittedMaskDefs = {};
  // Defs currently being built. A mask that (directly or through a chain) references itself while
  // its own body is emitted would recurse forever, so the second entry is rejected.
  std::unordered_set<MaskDefKey, MaskDefKeyHash> emittingMaskDefs = {};

 private:
  int nextDefId = 0;
};

static bool CompatibleSampledClock(const SVGAnimationBinding* primary,
                                   const SVGAnimationBinding* binding);

struct SVGShadowOverrides {
  std::unordered_map<const Node*, bool> showBehind = {};
  std::unordered_map<const Node*, bool> shadowOnly = {};
};

class SVGWriter : private SVGDocumentEmitterHost {
  friend class SVGExporter;

 public:
  SVGWriter(SVGBuilder* defs, SVGWriterContext* context, int indentSpaces = 2,
            bool convertTextToPath = true, LayoutContext* layoutContext = nullptr,
            PAGXDocument* doc = nullptr, bool bakeUnsupported = true, float rasterScale = 2.0f,
            std::vector<std::string>* warnings = nullptr,
            const SVGAnimationPlan* animation = nullptr, bool rejectUnsupported = false,
            bool animationStrict = false, std::vector<SVGDiagnostic>* diagnostics = nullptr,
            const SVGBudget& budget = {}, bool nativeText = false,
            const SVGExportOptions& exportOptions = {})
      : _defs(defs), _context(context), _indentSpaces(indentSpaces),
        _convertTextToPath(convertTextToPath), _nativeText(nativeText),
        _bakeUnsupported(bakeUnsupported), _rejectUnsupported(rejectUnsupported),
        _animationStrict(animationStrict), _rasterScale(rasterScale), _budget(budget),
        _warnings(warnings), _diagnostics(diagnostics), _layoutContext(layoutContext),
        _resolver(doc, budget.maxGeneratedElements), _doc(doc),
        _animWriter(animation, warnings, budget.maxSamplesPerTrack) {
    _exportOptions = exportOptions;
    _exportOptions.rasterScale = rasterScale;
    _exportOptions.budget = budget;
    _exportOptions.diagnostics = diagnostics;
    _exportOptions.exportAnimation = animation != nullptr;
    _exportOptions.staticPolicy =
        _rejectUnsupported ? SVGStaticExportPolicy::VectorOnly
                           : (_bakeUnsupported ? SVGStaticExportPolicy::PreserveAppearance
                                               : SVGStaticExportPolicy::BestEffort);
    _exportOptions.textMode = nativeText ? SVGTextExportMode::Native : SVGTextExportMode::Fidelity;
    float positionError = _exportOptions.animation.maxPositionError;
    if (!std::isfinite(positionError) || positionError <= 0) {
      positionError = SVGAnimationOptions{}.maxPositionError;
    }
    float alphaError = _exportOptions.animation.maxAlphaError;
    if (!std::isfinite(alphaError) || alphaError <= 0) {
      alphaError = SVGAnimationOptions{}.maxAlphaError;
    }
    _animWriter.ConfigureBudget(_context->budget, positionError, alphaError);
    _animWriter.SetIdPools(&_context->reservedIds, &_context->usedIds);
    _animWriter.SetStrictPolicy(_animationStrict);
    _animWriter.SetDiagnostics(_diagnostics);
    _animWriter.SetImageHrefResolver(&SVGWriter::ResolveImageHrefCallback, this);
  }

  bool rejected() const {
    return _rejected || _animWriter.failed() ||
           (_context->budget != nullptr && _context->budget->failed()) ||
           (_context->xmlBudget != nullptr && _context->xmlBudget->failed);
  }

  bool hasXmlBudgetFailure() const {
    return _context->xmlBudget != nullptr && _context->xmlBudget->failed;
  }

  std::string rejectionReason() const {
    if (_animWriter.failed()) {
      return _animWriter.failureReason();
    }
    if (_context->budget != nullptr && _context->budget->failed()) {
      return _context->budget->failureReason();
    }
    return {};
  }

  void writeLayer(SVGBuilder& out, const Layer* layer, const std::string& layerPath = {});

  /**
   * Pushes/pops the timeline drivers of one emitted Composition instance.
   */
  void BeginLayerInstance(const std::string& instancePath) {
    _scopePaths.push_back(instancePath);
    _animWriter.BeginInstance(instancePath);
  }

  void EndLayerInstance() {
    _animWriter.EndInstance();
    if (!_scopePaths.empty()) {
      _scopePaths.pop_back();
    }
  }

  const std::string& currentScopePath() const {
    return _scopePaths.empty() ? _rootScopePath : _scopePaths.back();
  }

 private:
  SVGBuilder* _defs = nullptr;
  SVGWriterContext* _context = nullptr;
  // Def id of the mask that applies to the mask body currently being written (a mask layer can
  // itself be masked). Empty when the body needs no inner mask.
  std::string _nestedMaskRef = {};
  int _indentSpaces = 2;
  bool _convertTextToPath = true;
  bool _nativeText = false;
  bool _bakeUnsupported = true;
  bool _rejectUnsupported = false;
  bool _animationStrict = false;
  bool _rejected = false;
  float _rasterScale = 2.0f;
  SVGExportOptions _exportOptions = {};
  std::unique_ptr<SVGDocumentEmitter> _documentEmitter = nullptr;
  Matrix _foldedBodyMatrix = {};
  std::string _foldedBodyLayerId = {};
  // Actual instance scope currently being written, matching the document scene's instance paths.
  std::vector<std::string> _scopePaths = {};
  const std::string _rootScopePath = "root";
  std::string _currentLayerPath = {};
  SVGBudget _budget = {};
  std::vector<std::string>* _warnings = nullptr;
  std::vector<SVGDiagnostic>* _diagnostics = nullptr;
  LayoutContext* _layoutContext = nullptr;
  ModifierResolver _resolver;
  PAGXDocument* _doc = nullptr;
  SVGAnimationWriter _animWriter;
  GPUContext _gpu;
  LayerBuildResult _buildResult = {};

  // Closed composite replacements, keyed by every layer path the patch consumes. A fully consumed
  // layer is skipped; a partially consumed pass-through container keeps its remaining children.
  struct CompositePatchFrame {
    std::string href = {};
    int64_t startUs = 0;
    int64_t endUs = 0;
  };
  struct CompositePatch {
    std::vector<CompositePatchFrame> frames = {};
    tgfx::Rect region = tgfx::Rect::MakeEmpty();
    const tgfx::Layer* coordinateSpace = nullptr;
    std::string blendStyle = {};
    int64_t periodUs = 0;
    bool repeat = false;
    bool dynamic = false;
    bool emitted = false;
  };
  struct CompositeLayerUse {
    size_t patch = 0;
    bool fullyConsumed = false;
  };
  std::vector<CompositePatch> _compositePatches = {};
  std::unordered_map<std::string, CompositeLayerUse> _compositeLayerUses = {};

  SVGShadowOverrides* _shadowOverrides = nullptr;

  // Total transform applied to the mask layer body while a <mask> / <clipPath> def is being
  // written. Set by writeMaskOrClipDef so the content writers do not have to recompute it.
  Matrix _maskContentTransform = {};

  // True while emitting a <clipPath> body. Inside <clipPath> the inside/outside test is driven by
  // clip-rule, not fill-rule, so the even-odd flag has to be written under a different name.
  bool _clipPathContent = false;

  // True while emitting a <mask> or <clipPath> definition body. Layer sizes are not painted
  // geometry there, so those layers keep plain <g> containers instead of nested <svg> viewports.
  bool _definitionBody = false;

  std::string generateId(const std::string& prefix) override {
    return _context->generateId(prefix);
  }

  std::string uniqueId(const std::string& desired) override {
    return _context->uniqueId(desired);
  }

  std::string uniqueDefinitionId(const std::string& desired) override {
    return _context->uniqueDefinitionId(desired);
  }

  void addWarning(std::string message, const char* reasonCode = "unsupported",
                  SVGDiagnosticAction action = SVGDiagnosticAction::Dropped,
                  const Node* source = nullptr) override {
    if (_warnings != nullptr) {
      _warnings->push_back(message);
    }
    if (_diagnostics != nullptr) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = reasonCode;
      diagnostic.nodeId = source == nullptr ? "" : source->id;
      diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
      diagnostic.message = std::move(message);
      diagnostic.action = action;
      diagnostic.stateSource = "template-static";
      diagnostic.outputClass = action == SVGDiagnosticAction::Rejected ? "none" : "native";
      if (action == SVGDiagnosticAction::Frozen) {
        diagnostic.consumedRangeOrFreezeTime = "template-static:t=0";
      }
      _diagnostics->push_back(std::move(diagnostic));
    }
  }

  static bool ResolveImageHrefCallback(const Image* image, std::string* href, std::string* reason,
                                       void* context) {
    auto* writer = static_cast<SVGWriter*>(context);
    return writer != nullptr && writer->resolveImageHref(image, href, reason);
  }

  bool resolveImageHref(const Image* image, std::string* href, std::string* reason) {
    if (image == nullptr || href == nullptr) {
      return false;
    }
    bool mimeRecognized = true;
    std::string failureReason;
    std::string resolved;
    const bool runtimeImage = image->getRuntimeImage() != nullptr;
    auto* context = runtimeImage ? _gpu.lockContext() : nullptr;
    resolved = GetImageHref(image, _context->sceneRuntime.get(), currentScopePath(),
                            _context->budget.get(), &mimeRecognized, ImageConsumer::ImagePattern,
                            context, nullptr, nullptr, &failureReason);
    if (runtimeImage) {
      _gpu.unlock();
    }
    if (resolved.empty()) {
      if (reason != nullptr) {
        *reason = !failureReason.empty()
                      ? failureReason
                      : (_context->budget != nullptr && _context->budget->failed()
                             ? _context->budget->failureReason()
                             : "image bytes are unavailable");
      }
      return false;
    }
    *href = std::move(resolved);
    return true;
  }

  bool resolveImageHref(const Image* image, ImageConsumer consumer, const std::string& instancePath,
                        int* outWidth, int* outHeight, std::string* href, bool* mimeRecognized,
                        std::string* reason) override {
    if (image == nullptr || href == nullptr) {
      return false;
    }
    bool recognized = true;
    std::string failureReason;
    const bool runtimeImage = image->getRuntimeImage() != nullptr;
    auto* context = runtimeImage ? _gpu.lockContext() : nullptr;
    std::string resolved =
        GetImageHref(image, _context->sceneRuntime.get(), instancePath, _context->budget.get(),
                     &recognized, consumer, context, outWidth, outHeight, &failureReason);
    if (runtimeImage) {
      _gpu.unlock();
    }
    if (mimeRecognized != nullptr) {
      *mimeRecognized = recognized;
    }
    if (resolved.empty()) {
      if (reason != nullptr) {
        *reason = !failureReason.empty()
                      ? failureReason
                      : (_context->budget != nullptr && _context->budget->failed()
                             ? _context->budget->failureReason()
                             : "image bytes are unavailable");
      }
      return false;
    }
    *href = std::move(resolved);
    return true;
  }

  std::string writeDocumentFilterAndStyleDefs(const std::vector<LayerFilter*>& filters,
                                              const std::vector<LayerStyle*>& styles,
                                              const Layer* owner,
                                              const std::string& filterId) override {
    return writeFilterAndStyleDefs(filters, styles, owner, nullptr, &filterId);
  }

  const Woff2FontResult* matchedWoff2Font(const Font* font) override {
    if (font == nullptr) {
      return nullptr;
    }
    auto found = _context->woff2Fonts.find(font);
    return found == _context->woff2Fonts.end() ? nullptr : &found->second;
  }

  const LayerBuildResult& ensureBuildResult();

  // Bakes one isolated layer into a PNG. ValidEmpty is a successful no-contribution, while Failed
  // means the requested bake could not be produced at all and PreserveAppearance must reject.
  enum class RasterizeResult { Baked, ValidEmpty, Failed };

  RasterizeResult rasterizeLayerAsImage(SVGBuilder& out, const Layer* layer);
  bool renderLayerAsImage(const Layer* layer, ExternalMaskMode maskMode, tgfx::Rect* bounds,
                          std::string* href);

  // Plans and renders every closed composite consumption needed by backdrop-dependent styles.
  bool prepareClosedCompositeBakes();

  // Emits the replacement image for one consumption at the anchor layer's document position.
  void writeCompositePatch(SVGBuilder& out, size_t patchIndex, const std::string& layerPath,
                           const Layer* anchorLayer, bool fullyConsumed);

  // Strict policies reject a missing closed bake; only BestEffort reports the dropped backdrop.
  void reportClosedCompositeFailure(const std::string& reason,
                                    const char* reasonCode = "backdrop-composite");

  /** True when the layer body is served by the document emitter. */
  bool layerUsesDocumentEmitter(const Layer* layer) const;

  /** Returns the document emitter shared by every layer in this export. */
  SVGDocumentEmitter& ensureDocumentEmitter();

  /** Applies the active instance, layer and definition state to the shared document emitter. */
  SVGDocumentEmitter& documentEmitterForScope();

  /** Emits one content pass through the document emitter. */
  void writeDocumentLayerContents(SVGBuilder& out, const Layer* layer, float alpha,
                                  LayerPlacement placement, bool acceptAnyPlacement);

  // Folds a wrapper's transform (and optional layer id) onto the elements the next body emits, so
  // callers can skip a container that would carry nothing else. endFoldedBodyTransform restores
  // the shared emitter.
  void beginFoldedBodyTransform(const Matrix& matrix, const std::string& layerId = {});
  void endFoldedBodyTransform();

  bool hasStructuralFilterAnimation(const Layer* layer) const;
  bool buildFilterVariants(const Layer* layer);
  void writeFilterStructureAnimates(SVGBuilder& out);
  struct FilterVariant {
    std::string id = {};
    std::string state = {};
  };
  struct FilterVariantSegment {
    double start = 0;
    double end = 0;
    size_t variant = 0;
  };
  std::vector<FilterVariant> _filterVariants = {};
  std::vector<FilterVariantSegment> _filterVariantSegments = {};
  double _filterVariantDurationSeconds = 0;
  LoopMode _filterVariantLoop = LoopMode::Once;
  bool _filterVariantPaused = false;

  // True when the layer owns no child nodes and its document body is a single element, so the
  // layer itself can be written as that element instead of a wrapper <g>.
  bool layerEmitsSingleElement(const Layer* layer) const;
  /** Returns the actual layer slot in the active scope, used for runtime rasterization and masks. */
  const SVGDocumentSceneLayer* scopedLayer(const Layer* layer) const;

  /** Returns the geometry radius a layer transform error acts on, in document pixels. */
  double layerTransformExtent(const Layer* layer) const;

  /** Writes the layer transform tracks with the document-space certificate extent applied. */
  size_t writeLayerTransformTracks(SVGBuilder& out, const Layer* layer);

  bool isSoftLightInnerShadowLayer(const Layer* layer) const;
  void writeSoftLightInnerShadowLayer(SVGBuilder& out, const Layer* layer);

  // Builds a hidden raw contour copy without descendant effects for excludeChildEffects styles.
  bool canPrepareEffectContourInput(const Layer* layer) const;
  std::string prepareEffectContourInput(SVGDocumentEmitter& emitter, const Layer* layer);
  void writeEffectContourLayer(SVGBuilder& out, SVGDocumentEmitter& emitter, const Layer* layer,
                               const Matrix& transform, bool rootLayer);

  // Finalizes deferred Baked animation candidates that no closed composite consumption replaced.
  void collectCompositeConsumedNodes(const Node* node,
                                     std::unordered_set<const Node*>* nodes) const;
  void reportUnconsumedDeferredCandidates();
  std::unordered_map<std::string, std::unordered_set<const Node*>> _compositeConsumedNodes = {};

  // Filter defs (write to _defs)
  // Returns an alpha-only input for the next filter stage: SourceAlpha for the original graphic,
  // otherwise a feColorMatrix that keeps the current chain output's alpha channel so chained
  // shadows consume the previous result instead of always the untouched source.
  std::string alphaChainInput(const std::string& source, int* alphaIndex);
  void writeShadowBlurAndOffset(float blurX, float blurY, float offsetX, float offsetY,
                                const std::string& blurResult, const std::string& offsetResult,
                                const Node* owner, float spread, const std::string& alphaInput);
  void writeShadowColorMatrix(const Color& c, const std::string& inResult,
                              const std::string& outResult, const Node* owner);
  // Emits a drop-shadow fragment (blur + offset + color matrix) and returns the
  // result name of the final colored shadow. Shared between DropShadowFilter and
  // DropShadowStyle which differ only in source node type.
  std::string writeDropShadowFragment(float blurX, float blurY, float offsetX, float offsetY,
                                      const Color& color, int shadowIndex, const Node* owner,
                                      float spread, const std::string& alphaInput);
  void writeDropShadowFilter(const DropShadowFilter* shadow, int& shadowIndex,
                             std::string& currentSource);
  // Emits an inner-shadow fragment (blur + offset + invert composite + color matrix)
  // and returns the result name of the final colored inner shadow. Shared between
  // InnerShadowFilter and InnerShadowStyle.
  std::string writeInnerShadowFragment(float blurX, float blurY, float offsetX, float offsetY,
                                       const Color& color, int shadowIndex, const Node* owner,
                                       float spread, const std::string& alphaInput);
  // Image-transforming filter primitives. Each reads from `currentSource` and
  // updates it to its own result so that a chain of filters (e.g. Blur →
  // ColorMatrix → Blend) flows through consecutive primitives rather than
  // each re-reading the original SourceGraphic.
  void writeColorMatrixFilter(const ColorMatrixFilter* cm, int& colorMatrixIndex,
                              std::string& currentSource);
  void writeBlendFilter(const BlendFilter* blend, int& shadowIndex, std::string& currentSource);

  // Emits an inline feMerge so a shadow filter's output becomes the chain input for later filters.
  std::string mergeShadowIntoChain(const std::string& shadowResult, const std::string& source,
                                   bool shadowOnly);
  std::string writeNoiseTurbulence(float size, float seed, const std::string& resultName,
                                   const Node* owner);
  std::string writeNoiseBand(float size, float density, float seed, bool isDark,
                             const std::string& label, const Node* owner);
  std::string writeNoiseMultiCore(float size, float density, float seed, float opacity,
                                  const std::string& id, const Node* owner);
  void writeNoiseFilter(const NoiseFilter* noise, int& noiseIndex, std::string& currentSource);
  void writeTextureFilter(const TextureFilter* texture, int& textureIndex,
                          std::string& currentSource);
  void writeNoiseResultBlend(const std::string& clippedResult, const std::string& filterId,
                             BlendMode blendMode, std::string& currentSource);
  void writeNoiseStyleClip(const std::string& noiseResult, const std::string& styleId);
  // Collected per-filter state fed into the final feMerge aggregation.
  struct ShadowAggregate {
    std::vector<std::string> dropShadowResults;
    std::vector<std::string> aboveResults;
    std::vector<std::string> innerShadowResults;
    bool needSourceGraphic = false;
  };
  std::string writeNoiseStyle(const NoiseStyle* noise, int& noiseStyleIndex);
  void writeFilterList(const std::vector<LayerFilter*>& filters, int& shadowIndex,
                       std::string& currentSource);
  void writeStyleList(const std::vector<LayerStyle*>& styles, int& shadowIndex,
                      ShadowAggregate& agg);
  // Merges the staged style results. When mergedSource is provided, the merge is named so a later
  // filter stage can consume the complete styled output instead of SourceGraphic.
  void writeShadowMerge(const ShadowAggregate& agg, const std::string& currentSource,
                        std::string* mergedSource);
  std::string writeFilterAndStyleDefs(const std::vector<LayerFilter*>& filters,
                                      const std::vector<LayerStyle*>& styles, const Layer* owner,
                                      const SVGShadowOverrides* overrides = nullptr,
                                      const std::string* forcedFilterId = nullptr,
                                      bool applyScrollRect = true);

  // Mask / clip-path defs
  using ContentWriter = void (SVGWriter::*)(SVGBuilder&, const Layer*);
  std::string writeMaskOrClipDef(const Layer* maskLayer, const Layer* owner, MaskType maskType);
  const SVGDocumentSceneLayer* actualMask(const Layer* owner) const;

  // Transform from the mask layer's local space into the owner's parent space, matching
  // Layer::getRelativeMatrix3D(owner) which excludes the owner's own matrix.
  Matrix maskRelativeMatrix(const Layer* maskLayer, const Layer* owner);

  // Stable identity of the parent space a mask body is placed in. Two owners in different parents
  // need distinct defs because the relative matrix differs, and repeated copies of one authored
  // parent are distinct spaces as well.
  std::string maskSpaceKey(const Layer* owner) const;

  // Accumulated transform from the document root down to and including `layer`.
  Matrix accumulatedLayerMatrix(const Layer* layer);
  void writeMaskContent(SVGBuilder& out, const Layer* layer);
  void writeClipPathContent(SVGBuilder& out, const Layer* layer);
  void writeDocumentClipPathContent(SVGBuilder& out, const Layer* layer, const Matrix& transform);
  void writeClipPathContentRecursive(SVGBuilder& out, const Layer* layer,
                                     const Matrix& parentMatrix = {});
  std::string writeMaskDef(const Layer* maskLayer, const Layer* owner,
                           MaskType maskType = MaskType::Alpha);
  std::string writeClipPathDef(const Layer* maskLayer, const Layer* owner);
  // Returns the actual parent layer of `layer` in the document scene's instance graph, or nullptr
  // for top-level layers. writeMaskDef/writeClipPathDef use it to detect cross-parent mask
  // references, where the mask no longer shares the owner's parent space.
  const Layer* findLayerParent(const Layer* layer) const;

  /** Returns true when the layer is another layer's mask and must not be painted as content. */
  bool isMaskOwner(const Layer* layer) const;
  // Mirrors tgfx Layer::hasValidMask() on the runtime binding: the bound mask must exist, be
  // visible, differ from the owner and resolve to the same top-level layer root.
  bool hasValidMask(const Layer* layer) const;
  // True when the layer's alpha must be applied to the composited result rather than each painter.
  bool needsLayerIsolation(const Layer* layer) const;
  // True when the layer's authored size is emitted as a nested <svg> viewport instead of a <g>.
  // Mask and clip definitions keep plain <g> containers because their size is not painted geometry.
  bool layerUsesViewport(const Layer* layer) const;
  // True when the layer needs its own outer element for a visual, masking, clipping, animation,
  // viewport-size or composition requirement. A bare pass-through layer needs none.
  bool layerNeedsContainer(const Layer* layer, bool scrollRectClip, bool hasScrollOffset,
                           bool animated) const;
  // True when a container layer's transform can fold onto the emitted draws instead of keeping
  // a wrapper; a layer whose id the body cannot carry and a sized layer never fold.
  bool layerCanFoldTransform(const Layer* layer, bool scrollRectClip, bool hasScrollOffset,
                             bool hasMask) const;
  // Opens the layer's outer element: a nested <svg> viewport carrying the authored width/height
  // with overflow="visible" when the layer has a size, otherwise a <g>.
  void openLayerContainer(SVGBuilder& out, const Layer* layer);
  // Emits a <clipPath> in _defs for layer->scrollRect and returns the generated id.
  // Caller wires the id onto the group as clip-path="url(#...)".
  std::string writeScrollRectClipDef(const Layer* layer);
  // Returns true when the layer's actual content extends outside scrollRect.
  bool scrollRectNeedsClip(const Layer* layer) const;
  // Writes the non-content attributes of a layer's container (id, opacity, visibility,
  // style, filter, mask/clipPath, transform, scrollRect clip). Geometry and child layers are
  // emitted separately after closeElementStart() in writeLayer. Used for the no-mask path that
  // emits a single container; with a mask the writer splits attributes across an outer/inner pair
  // via the helpers below.
  void writeLayerGroupAttributes(SVGBuilder& out, const Layer* layer, const std::string& filterId,
                                 bool scrollRectClip, bool hostedTransform,
                                 std::string* deferredScrollClipId);
  // Outer-container attributes (no transform/filter). These are interpreted in the layer's *parent*
  // coordinate space — crucial for mask/clip-path so the mask userSpaceOnUse coordinates land in
  // the same space tgfx evaluates the mask in (Layer::getMaskData uses
  // mask->getRelativeMatrix3D(owner), which resolves to the parent space when mask and owner share
  // a parent).
  void writeLayerOuterAttributes(SVGBuilder& out, const Layer* layer);
  // Writes a legal authored layer id on an ordinary output node; illegal XML names are omitted.
  void writeLayerOutputId(SVGBuilder& out, const Layer* layer);
  // Inner-container attributes (transform + filter + scrollRect clip). Applied below the outer
  // container so the layer's own transform never reinterprets the mask, and so userSpaceOnUse
  // filter bounds stay in the same local space as the content.
  void writeLayerInnerAttributes(SVGBuilder& out, const Layer* layer, const std::string& filterId,
                                 bool scrollRectClip, bool hostedTransform,
                                 std::string* deferredScrollClipId);
  // Emits contents + composition layers + child layers. Used both for the
  // container path (inside the layer's outer element) and for the bare pass-through path.
  // suppressOwnBackground skips this layer's background draws because a closed
  // composite patch replaced them; its foreground and remaining children stay vector.
  void writeLayerBody(SVGBuilder& out, const Layer* layer, const std::string& layerPath,
                      float perChildAlpha = 1.0f, bool suppressOwnBackground = false);

  // Writes flood-color (and optional flood-opacity) on the current feFlood element, with Display
  // P3 override when the color's colorSpace is DisplayP3.
  void applyFloodColor(const Color& color, const Node* owner, const char* channelName);
};

//==============================================================================
// SVGWriter – filter defs
//==============================================================================

void SVGWriter::writeShadowBlurAndOffset(float blurX, float blurY, float offsetX, float offsetY,
                                         const std::string& blurResult,
                                         const std::string& offsetResult, const Node* owner,
                                         float spread, const std::string& alphaInput) {
  // A non-zero spread grows or shrinks the shadow silhouette before it is blurred, which is what
  // feMorphology does; without it a spread style renders like a plain shadow.
  std::string blurInput = alphaInput;
  bool spreadAnimated = owner != nullptr && _animWriter.HasSpreadAnimates(owner);
  int spreadDirection = spread > 0.0f ? 1 : (spread < 0.0f ? -1 : 1);
  if (spreadAnimated) {
    spreadDirection = _animWriter.SpreadDirection(owner);
    if (spreadDirection == 0) {
      // feMorphology's operator is discrete and the radius is unsigned, so a track that crosses
      // zero has no faithful animation.
      addWarning("shadow spread on '" + owner->id +
                     "' changes sign; the animated track is dropped and the static spread is used.",
                 "animation-rejected");
      _rejected = _rejected || _rejectUnsupported || _animationStrict;
      spreadAnimated = false;
      spreadDirection = spread > 0.0f ? 1 : (spread < 0.0f ? -1 : 1);
    }
  }
  if (spread != 0.0f || spreadAnimated) {
    std::string morphResult = blurResult + "Spread";
    _defs->openElement("feMorphology");
    _defs->addAttribute("in", alphaInput);
    _defs->addAttribute("operator", spreadDirection > 0 ? "dilate" : "erode");
    _defs->addAttribute("radius", FloatToString(std::fabs(spread)));
    _defs->addAttribute("result", morphResult);
    if (spreadAnimated) {
      _defs->closeElementStart();
      _animWriter.WriteSpreadRadiusAnimates(*_defs, owner);
      _defs->closeElement();
    } else {
      _defs->closeElementSelfClosing();
    }
    blurInput = morphResult;
  }

  _defs->openElement("feGaussianBlur");
  _defs->addAttribute("in", blurInput);
  _defs->addAttribute("stdDeviation", FormatBlurStdDev(blurX, blurY));
  _defs->addAttribute("result", blurResult);
  if (owner == nullptr || !_animWriter.HasFilterBlurAnimates(owner)) {
    _defs->closeElementSelfClosing();
  } else {
    _defs->closeElementStart();
    _animWriter.WriteFilterBlurAnimates(*_defs, owner);
    _defs->closeElement();
  }

  _defs->openElement("feOffset");
  _defs->addAttribute("in", blurResult);
  _defs->addAttributeIfNonZero("dx", offsetX);
  _defs->addAttributeIfNonZero("dy", offsetY);
  _defs->addAttribute("result", offsetResult);
  if (owner == nullptr || !_animWriter.HasFilterOffsetAnimates(owner)) {
    _defs->closeElementSelfClosing();
  } else {
    _defs->closeElementStart();
    _animWriter.WriteFilterOffsetAnimates(*_defs, owner);
    _defs->closeElement();
  }
}

// feColorMatrix row form: r g b a t — each row outputs <ch>*alpha + t. Here we drive only the
// constant column with the flood color so the source alpha is preserved in the output alpha
// channel.
static std::string ShadowColorMatrixValues(const Color& c) {
  std::string values;
  values.reserve(80);
  values += "0 0 0 0 ";
  values += FloatToString(c.red);
  values += " 0 0 0 0 ";
  values += FloatToString(c.green);
  values += " 0 0 0 0 ";
  values += FloatToString(c.blue);
  values += " 0 0 0 ";
  values += FloatToString(c.alpha);
  values += " 0";
  return values;
}

void SVGWriter::writeShadowColorMatrix(const Color& c, const std::string& inResult,
                                       const std::string& outResult, const Node* owner) {
  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", inResult);
  _defs->addAttribute("type", "matrix");
  _defs->addAttribute("values", ShadowColorMatrixValues(c));
  _defs->addAttribute("result", outResult);
  if (owner != nullptr && _animWriter.HasShadowColorAnimates(owner)) {
    _defs->closeElementStart();
    _animWriter.WriteShadowColorAnimates(*_defs, owner);
    _defs->closeElement();
  } else {
    _defs->closeElementSelfClosing();
  }
}

std::string SVGWriter::alphaChainInput(const std::string& source, int* alphaIndex) {
  if (source.empty() || source == "SourceGraphic") {
    return "SourceAlpha";
  }
  // Filter primitives consume the alpha channel directly; feeding the previous shadow result keeps
  // the chain's accumulated offset without an extra alpha extraction matrix.
  (void)alphaIndex;
  return source;
}

std::string SVGWriter::writeDropShadowFragment(float blurX, float blurY, float offsetX,
                                               float offsetY, const Color& color, int shadowIndex,
                                               const Node* owner, float spread,
                                               const std::string& alphaInput) {
  std::string idx = std::to_string(shadowIndex);
  std::string offsetResult = "shadowOffset" + idx;
  std::string shadowResult = "shadow" + idx;
  writeShadowBlurAndOffset(blurX, blurY, offsetX, offsetY, "shadowBlur" + idx, offsetResult, owner,
                           spread, alphaInput);
  writeShadowColorMatrix(color, offsetResult, shadowResult, owner);
  return shadowResult;
}

void SVGWriter::writeDropShadowFilter(const DropShadowFilter* shadow, int& shadowIndex,
                                      std::string& currentSource) {
  auto idx = std::to_string(shadowIndex++);
  auto alphaResult = "filterShadowAlpha" + idx;
  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", currentSource);
  _defs->addAttribute("type", "matrix");
  _defs->addAttribute("values", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0");
  _defs->addAttribute("result", alphaResult);
  _defs->closeElementSelfClosing();

  auto blurResult = "filterShadowBlur" + idx;
  auto offsetResult = "filterShadowOffset" + idx;
  writeShadowBlurAndOffset(shadow->blurX, shadow->blurY, shadow->offsetX, shadow->offsetY,
                           blurResult, offsetResult, shadow, 0.0f, alphaResult);

  auto shadowResult = "filterShadow" + idx;
  writeShadowColorMatrix(shadow->color, offsetResult, shadowResult, shadow);
  bool shadowOnly = shadow->shadowOnly;
  if (_shadowOverrides != nullptr) {
    auto iter = _shadowOverrides->shadowOnly.find(shadow);
    if (iter != _shadowOverrides->shadowOnly.end()) {
      shadowOnly = iter->second;
    }
  }
  if (shadowOnly) {
    currentSource = shadowResult;
    return;
  }

  auto mergedResult = "filterShadowMerged" + idx;
  _defs->openElement("feMerge");
  _defs->addAttribute("result", mergedResult);
  _defs->closeElementStart();
  _defs->openElement("feMergeNode");
  _defs->addAttribute("in", shadowResult);
  _defs->closeElementSelfClosing();
  _defs->openElement("feMergeNode");
  _defs->addAttribute("in", currentSource);
  _defs->closeElementSelfClosing();
  _defs->closeElement();
  currentSource = mergedResult;
}

std::string SVGWriter::writeInnerShadowFragment(float blurX, float blurY, float offsetX,
                                                float offsetY, const Color& color, int shadowIndex,
                                                const Node* owner, float spread,
                                                const std::string& alphaInput) {
  std::string idx = std::to_string(shadowIndex);
  std::string offsetResult = "innerOffset" + idx;
  std::string compositeResult = "innerComposite" + idx;
  std::string shadowResult = "innerShadow" + idx;
  writeShadowBlurAndOffset(blurX, blurY, offsetX, offsetY, "innerBlur" + idx, offsetResult, owner,
                           spread, alphaInput);

  // Inner shadow carves away the offset/blurred alpha from inside the source:
  // result = k1*S*O + k2*S = S*(1 - O), where S is the incoming alpha and O = offsetResult.
  // This keeps only the portion of the source that is NOT covered by the offset
  // blur, producing the shadow along the inner edge opposite the offset direction.
  _defs->openElement("feComposite");
  _defs->addAttribute("in", alphaInput);
  _defs->addAttribute("in2", offsetResult);
  _defs->addAttribute("operator", "arithmetic");
  _defs->addAttribute("k1", "-1");
  _defs->addAttribute("k2", "1");
  _defs->addAttribute("result", compositeResult);
  _defs->closeElementSelfClosing();

  writeShadowColorMatrix(color, compositeResult, shadowResult, owner);
  return shadowResult;
}

void SVGWriter::writeColorMatrixFilter(const ColorMatrixFilter* cm, int& colorMatrixIndex,
                                       std::string& currentSource) {
  std::string idx = std::to_string(colorMatrixIndex++);
  std::string resultName = "colorMatrix" + idx;
  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", currentSource);
  _defs->addAttribute("type", "matrix");
  _defs->addAttribute("values", JoinFloats(cm->matrix.data(), cm->matrix.size(), ' '));
  _defs->addAttribute("result", resultName);
  _defs->closeElementSelfClosing();
  currentSource = resultName;
}

void SVGWriter::writeBlendFilter(const BlendFilter* blend, int& shadowIndex,
                                 std::string& currentSource) {
  std::string idx = std::to_string(shadowIndex++);
  std::string floodResult = "blendFlood" + idx;
  _defs->openElement("feFlood");
  _defs->addAttribute("result", floodResult);
  applyFloodColor(blend->color, blend, "color");

  // PAGX's BlendFilter treats the stored color as the source and the layer
  // content as the destination (backdrop) — see
  // tgfx::ColorFilter::Blend / ModeColorFilter::asFragmentProcessor. SVG's
  // feBlend expects `in` to be the top/source and `in2` to be the bottom/dst,
  // so the flood color is the `in` and the current chain result is the `in2`.
  std::string blendResult = "blendResult" + idx;
  _defs->openElement("feBlend");
  _defs->addAttribute("in", floodResult);
  _defs->addAttribute("in2", currentSource);
  // Use the feBlend-specific lookup — modes without an feBlend equivalent
  // (plus-lighter / plus-darker) intentionally fall back to the default mode.
  auto modeStr = BlendModeToFEBlendString(blend->blendMode);
  if (modeStr) {
    _defs->addAttribute("mode", modeStr);
  } else {
    // plus-lighter / plus-darker have no feBlend equivalent; falling back to the default mode must
    // not look like a successful export.
    addWarning("BlendFilter blend mode has no feBlend equivalent and was emitted as normal.");
  }
  _defs->addAttribute("result", blendResult);
  _defs->closeElementSelfClosing();

  // Clip the blend output to the current chain's alpha so the solid flood
  // rectangle is confined to the visible layer silhouette. Using
  // `currentSource` as the mask keeps the blend correctly chained after
  // upstream filters (e.g. Blur widens alpha → the blend follows).
  std::string blendOut = "blendOut" + idx;
  _defs->openElement("feComposite");
  _defs->addAttribute("in", blendResult);
  _defs->addAttribute("in2", currentSource);
  _defs->addAttribute("operator", "in");
  _defs->addAttribute("result", blendOut);
  _defs->closeElementSelfClosing();
  currentSource = blendOut;
}

//==============================================================================
// SVGWriter – noise filter primitives
//==============================================================================

std::string SVGWriter::writeNoiseTurbulence(float size, float seed, const std::string& resultName,
                                            const Node* owner) {
  // SVG filter primitives operate in document units and do not receive the runtime content scale
  // used by GPU rasterization, so exported noise frequency intentionally derives from authoring size.
  auto freq = size > 0.0f ? 1.0f / size : 0.25f;
  _defs->openElement("feTurbulence");
  _defs->addAttribute("type", "fractalNoise");
  _defs->addAttribute("baseFrequency", FloatToString(freq));
  _defs->addAttribute("stitchTiles", "stitch");
  _defs->addAttribute("numOctaves", "3");
  _defs->addAttribute("seed", FloatToString(seed));
  _defs->addAttribute("result", resultName);
  bool sizeAnimated = owner != nullptr && _animWriter.HasNoiseSizeAnimates(owner);
  bool seedAnimated = owner != nullptr && _animWriter.HasNoiseSeedAnimates(owner);
  if (sizeAnimated || seedAnimated) {
    _defs->closeElementStart();
    if (sizeAnimated) {
      _animWriter.WriteNoiseSizeAnimates(*_defs, owner);
    }
    if (seedAnimated) {
      _animWriter.WriteNoiseSeedAnimates(*_defs, owner);
    }
    _defs->closeElement();
  } else {
    _defs->closeElementSelfClosing();
  }
  return resultName;
}

std::string SVGWriter::writeNoiseBand(float size, float density, float seed, bool isDark,
                                      const std::string& label, const Node* owner) {
  auto turbResult = writeNoiseTurbulence(size, seed, "turb" + label, owner);

  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", turbResult);
  _defs->addAttribute("type", "luminanceToAlpha");
  _defs->addAttribute("result", "luma" + label);
  _defs->closeElementSelfClosing();

  // The band geometry is shared with the importer so density survives a round trip.
  const auto band = isDark ? MakeDarkNoiseBand(density) : MakeBrightNoiseBand(density);
  const int lower = band.lower;
  const int upper = band.upper;
  std::string table;
  table.reserve(300);
  for (int i = 0; i < 100; i++) {
    table += (i >= lower && i <= upper) ? "1 " : "0 ";
  }
  table.pop_back();

  _defs->openElement("feComponentTransfer");
  _defs->addAttribute("in", "luma" + label);
  _defs->addAttribute("result", "band" + label);
  _defs->closeElementStart();
  _defs->openElement("feFuncA");
  _defs->addAttribute("type", "discrete");
  _defs->addAttribute("tableValues", table);
  _defs->closeElementSelfClosing();
  _defs->closeElement();
  return "band" + label;
}

std::string SVGWriter::writeNoiseMultiCore(float size, float density, float seed, float opacity,
                                           const std::string& id, const Node* owner) {
  auto turbResult = writeNoiseTurbulence(size, seed, "n" + id, owner);

  _defs->openElement("feComponentTransfer");
  _defs->addAttribute("in", turbResult);
  _defs->addAttribute("result", "contrast" + id);
  _defs->closeElementStart();
  _defs->openElement("feFuncR");
  _defs->addAttribute("type", "linear");
  _defs->addAttribute("slope", "2");
  _defs->addAttribute("intercept", "-0.5");
  _defs->closeElementSelfClosing();
  _defs->openElement("feFuncG");
  _defs->addAttribute("type", "linear");
  _defs->addAttribute("slope", "2");
  _defs->addAttribute("intercept", "-0.5");
  _defs->closeElementSelfClosing();
  _defs->openElement("feFuncB");
  _defs->addAttribute("type", "linear");
  _defs->addAttribute("slope", "2");
  _defs->addAttribute("intercept", "-0.5");
  _defs->closeElementSelfClosing();
  _defs->closeElement();

  const auto band = MakeDarkNoiseBand(density);
  const int lower = band.lower;
  const int upper = band.upper;
  std::string table;
  table.reserve(300);
  for (int i = 0; i < 100; i++) {
    table += (i >= lower && i <= upper) ? "1 " : "0 ";
  }
  table.pop_back();

  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", turbResult);
  _defs->addAttribute("type", "luminanceToAlpha");
  _defs->addAttribute("result", "luma" + id);
  _defs->closeElementSelfClosing();

  _defs->openElement("feComponentTransfer");
  _defs->addAttribute("in", "luma" + id);
  _defs->addAttribute("result", "band" + id);
  _defs->closeElementStart();
  _defs->openElement("feFuncA");
  _defs->addAttribute("type", "discrete");
  _defs->addAttribute("tableValues", table);
  _defs->closeElementSelfClosing();
  _defs->closeElement();

  _defs->openElement("feComposite");
  _defs->addAttribute("in", "contrast" + id);
  _defs->addAttribute("in2", "band" + id);
  _defs->addAttribute("operator", "in");
  _defs->addAttribute("result", "masked" + id);
  _defs->closeElementSelfClosing();

  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", "masked" + id);
  _defs->addAttribute("type", "matrix");
  auto clampedOpacity = std::clamp(opacity, 0.0f, 1.0f);
  std::string opacityValues = "1 0 0 0 0 0 1 0 0 0 0 0 1 0 0 0 0 0 ";
  opacityValues += FloatToString(clampedOpacity);
  opacityValues += " 0";
  _defs->addAttribute("values", opacityValues);
  _defs->addAttribute("result", "final" + id);
  _defs->closeElementSelfClosing();
  return "final" + id;
}

void SVGWriter::writeNoiseResultBlend(const std::string& clippedResult, const std::string& filterId,
                                      BlendMode blendMode, std::string& currentSource) {
  auto resultName = "noiseOut" + filterId;
  _defs->openElement("feBlend");
  _defs->addAttribute("in", clippedResult);
  _defs->addAttribute("in2", currentSource);
  auto modeStr = BlendModeToFEBlendString(blendMode);
  if (modeStr) {
    _defs->addAttribute("mode", modeStr);
  }
  _defs->addAttribute("result", resultName);
  _defs->closeElementSelfClosing();
  currentSource = resultName;
}

void SVGWriter::writeNoiseFilter(const NoiseFilter* noise, int& noiseIndex,
                                 std::string& currentSource) {
  if (noise->size <= 0.0f) {
    return;
  }
  std::string filterId = "noise" + std::to_string(noiseIndex++);

  if (noise->mode == NoiseMode::Mono) {
    auto band =
        writeNoiseBand(noise->size, noise->density, noise->seed, true, "Dark" + filterId, noise);
    _defs->openElement("feFlood");
    _defs->addAttribute("result", "flood" + filterId);
    applyFloodColor(noise->color, noise, "color");

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "flood" + filterId);
    _defs->addAttribute("in2", band);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "colored" + filterId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "colored" + filterId);
    _defs->addAttribute("in2", currentSource);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "clipped" + filterId);
    _defs->closeElementSelfClosing();

    writeNoiseResultBlend("clipped" + filterId, filterId, noise->blendMode, currentSource);
    return;
  }

  if (noise->mode == NoiseMode::Duo) {
    auto dark =
        writeNoiseBand(noise->size, noise->density, noise->seed, true, "Dark" + filterId, noise);
    auto bright =
        writeNoiseBand(noise->size, noise->density, noise->seed, false, "Bright" + filterId, noise);

    _defs->openElement("feComposite");
    _defs->addAttribute("in", dark);
    _defs->addAttribute("in2", bright);
    _defs->addAttribute("operator", "out");
    _defs->addAttribute("result", "duoDark" + filterId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feFlood");
    _defs->addAttribute("result", "floodDark" + filterId);
    applyFloodColor(noise->firstColor, noise, "firstColor");

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "floodDark" + filterId);
    _defs->addAttribute("in2", "duoDark" + filterId);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "darkColored" + filterId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feFlood");
    _defs->addAttribute("result", "floodBright" + filterId);
    applyFloodColor(noise->secondColor, noise, "secondColor");

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "floodBright" + filterId);
    _defs->addAttribute("in2", bright);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "brightColored" + filterId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feBlend");
    _defs->addAttribute("in", "darkColored" + filterId);
    _defs->addAttribute("in2", "brightColored" + filterId);
    _defs->addAttribute("mode", "screen");
    _defs->addAttribute("result", "duo" + filterId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "duo" + filterId);
    _defs->addAttribute("in2", currentSource);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "clipped" + filterId);
    _defs->closeElementSelfClosing();

    writeNoiseResultBlend("clipped" + filterId, filterId, noise->blendMode, currentSource);
    return;
  }

  auto multiResult = writeNoiseMultiCore(noise->size, noise->density, noise->seed, noise->opacity,
                                         filterId, noise);

  _defs->openElement("feComposite");
  _defs->addAttribute("in", multiResult);
  _defs->addAttribute("in2", currentSource);
  _defs->addAttribute("operator", "in");
  _defs->addAttribute("result", "clipped" + filterId);
  _defs->closeElementSelfClosing();

  writeNoiseResultBlend("clipped" + filterId, filterId, noise->blendMode, currentSource);
}

std::string SVGWriter::writeNoiseStyle(const NoiseStyle* noise, int& noiseStyleIndex) {
  if (noise->size <= 0.0f) {
    return {};
  }
  std::string styleId = "noiseStyle" + std::to_string(noiseStyleIndex++);

  if (noise->mode == NoiseMode::Mono) {
    auto band =
        writeNoiseBand(noise->size, noise->density, noise->seed, true, "Dark" + styleId, noise);
    _defs->openElement("feFlood");
    _defs->addAttribute("result", "flood" + styleId);
    applyFloodColor(noise->color, noise, "color");

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "flood" + styleId);
    _defs->addAttribute("in2", band);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "colored" + styleId);
    _defs->closeElementSelfClosing();

    writeNoiseStyleClip("colored" + styleId, styleId);
    return "noiseStyleOut" + styleId;
  }

  if (noise->mode == NoiseMode::Duo) {
    auto dark =
        writeNoiseBand(noise->size, noise->density, noise->seed, true, "Dark" + styleId, noise);
    auto bright =
        writeNoiseBand(noise->size, noise->density, noise->seed, false, "Bright" + styleId, noise);

    _defs->openElement("feComposite");
    _defs->addAttribute("in", dark);
    _defs->addAttribute("in2", bright);
    _defs->addAttribute("operator", "out");
    _defs->addAttribute("result", "duoDark" + styleId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feFlood");
    _defs->addAttribute("result", "floodDark" + styleId);
    applyFloodColor(noise->firstColor, noise, "firstColor");

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "floodDark" + styleId);
    _defs->addAttribute("in2", "duoDark" + styleId);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "darkColored" + styleId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feFlood");
    _defs->addAttribute("result", "floodBright" + styleId);
    applyFloodColor(noise->secondColor, noise, "secondColor");

    _defs->openElement("feComposite");
    _defs->addAttribute("in", "floodBright" + styleId);
    _defs->addAttribute("in2", bright);
    _defs->addAttribute("operator", "in");
    _defs->addAttribute("result", "brightColored" + styleId);
    _defs->closeElementSelfClosing();

    _defs->openElement("feBlend");
    _defs->addAttribute("in", "darkColored" + styleId);
    _defs->addAttribute("in2", "brightColored" + styleId);
    _defs->addAttribute("mode", "screen");
    _defs->addAttribute("result", "duo" + styleId);
    _defs->closeElementSelfClosing();

    writeNoiseStyleClip("duo" + styleId, styleId);
    return "noiseStyleOut" + styleId;
  }

  auto multiResult =
      writeNoiseMultiCore(noise->size, noise->density, noise->seed, noise->opacity, styleId, noise);

  writeNoiseStyleClip(multiResult, styleId);
  return "noiseStyleOut" + styleId;
}

void SVGWriter::writeNoiseStyleClip(const std::string& noiseResult, const std::string& styleId) {
  auto resultName = "noiseStyleOut" + styleId;
  _defs->openElement("feComposite");
  _defs->addAttribute("in", noiseResult);
  _defs->addAttribute("in2", "SourceGraphic");
  _defs->addAttribute("operator", "in");
  _defs->addAttribute("result", resultName);
  _defs->closeElementSelfClosing();
}

void SVGWriter::writeTextureFilter(const TextureFilter* texture, int& textureIndex,
                                   std::string& currentSource) {
  auto params = MakeSVGTextureFilterParams(texture);

  // Keep the primitive for identity parameters. Removing it would preserve the pixels but lose the
  // TextureFilter type and editable parameters during SVG round-trip.
  auto filterId = std::to_string(textureIndex++);
  auto noiseResult = "textureNoise" + filterId;
  _defs->openElement("feTurbulence");
  _defs->addAttribute("baseFrequency",
                      FloatToString(params.frequencyX) + " " + FloatToString(params.frequencyY));
  _defs->addAttribute("type", "fractalNoise");
  _defs->addAttribute("numOctaves", "3");
  _defs->addAttribute("seed", std::to_string(params.svgSeed));
  _defs->addAttribute("data-pagx-seed", std::to_string(params.seed));
  _defs->addAttribute("data-pagx-size-x", FloatToString(params.sizeX));
  _defs->addAttribute("data-pagx-size-y", FloatToString(params.sizeY));
  _defs->addAttribute("data-pagx-radius", FloatToString(params.radius));
  _defs->addAttribute("result", noiseResult);
  _defs->closeElementSelfClosing();

  auto displacedResult = "textureDisplaced" + filterId;
  _defs->openElement("feDisplacementMap");
  _defs->addAttribute("in", currentSource);
  _defs->addAttribute("in2", noiseResult);
  _defs->addAttribute("scale", FloatToString(params.displacementScale));
  _defs->addAttribute("xChannelSelector", "R");
  _defs->addAttribute("yChannelSelector", "G");
  _defs->addAttribute("result", displacedResult);
  _defs->closeElementSelfClosing();
  if (!params.clipToShape) {
    currentSource = displacedResult;
    return;
  }

  auto atopResult = "textureAtop" + filterId;
  _defs->openElement("feComposite");
  _defs->addAttribute("in", displacedResult);
  _defs->addAttribute("in2", currentSource);
  _defs->addAttribute("operator", "atop");
  _defs->addAttribute("result", atopResult);
  _defs->closeElementSelfClosing();
  currentSource = atopResult;
}

void SVGWriter::writeFilterList(const std::vector<LayerFilter*>& filters, int& shadowIndex,
                                std::string& currentSource) {
  int colorMatrixIndex = 0;
  int blurIndex = 0;
  int noiseIndex = 0;
  int alphaIndex = 0;
  int textureIndex = 0;
  const bool hasTextureFilter = std::any_of(filters.begin(), filters.end(), IsTextureFilterNode);
  bool shadowChain = false;
  for (const auto* filter : filters) {
    switch (filter->nodeType()) {
      case NodeType::BlurFilter: {
        auto blur = static_cast<const BlurFilter*>(filter);
        std::string resultName = "blurred" + std::to_string(blurIndex++);
        _defs->openElement("feGaussianBlur");
        _defs->addAttribute("in", currentSource);
        _defs->addAttribute("stdDeviation", FormatBlurStdDev(blur->blurX, blur->blurY));
        _defs->addAttribute("result", resultName);
        if (_animWriter.HasFilterBlurAnimates(blur)) {
          _defs->closeElementStart();
          _animWriter.WriteFilterBlurAnimates(*_defs, blur);
          _defs->closeElement();
        } else {
          _defs->closeElementSelfClosing();
        }
        currentSource = resultName;
        shadowChain = false;
        break;
      }
      case NodeType::DropShadowFilter: {
        auto shadow = static_cast<const DropShadowFilter*>(filter);
        if (hasTextureFilter) {
          // Texture makes filter order observable because DropShadow must consume the displaced
          // source. Preserve the established aggregate output for non-texture chains.
          writeDropShadowFilter(shadow, shadowIndex, currentSource);
        } else {
          // A shadow after another shadow consumes the previous shadow output so offsets
          // accumulate; a shadow after a non-shadow stage reads SourceAlpha.
          std::string alphaInput =
              shadowChain ? alphaChainInput(currentSource, &alphaIndex) : "SourceAlpha";
          std::string shadowResult = writeDropShadowFragment(
              shadow->blurX, shadow->blurY, shadow->offsetX, shadow->offsetY, shadow->color,
              shadowIndex++, filter, 0.0f, alphaInput);
          bool shadowOnly = shadow->shadowOnly;
          if (_shadowOverrides != nullptr) {
            auto iter = _shadowOverrides->shadowOnly.find(filter);
            if (iter != _shadowOverrides->shadowOnly.end()) {
              shadowOnly = iter->second;
            }
          }
          currentSource = mergeShadowIntoChain(shadowResult, currentSource, shadowOnly);
        }
        shadowChain = true;
        break;
      }
      case NodeType::InnerShadowFilter: {
        auto shadow = static_cast<const InnerShadowFilter*>(filter);
        std::string alphaInput =
            shadowChain ? alphaChainInput(currentSource, &alphaIndex) : "SourceAlpha";
        std::string shadowResult =
            writeInnerShadowFragment(shadow->blurX, shadow->blurY, shadow->offsetX, shadow->offsetY,
                                     shadow->color, shadowIndex++, filter, 0.0f, alphaInput);
        bool shadowOnly = shadow->shadowOnly;
        if (_shadowOverrides != nullptr) {
          auto iter = _shadowOverrides->shadowOnly.find(filter);
          if (iter != _shadowOverrides->shadowOnly.end()) {
            shadowOnly = iter->second;
          }
        }
        currentSource = mergeShadowIntoChain(shadowResult, currentSource, shadowOnly);
        shadowChain = true;
        break;
      }
      case NodeType::ColorMatrixFilter:
        writeColorMatrixFilter(static_cast<const ColorMatrixFilter*>(filter), colorMatrixIndex,
                               currentSource);
        shadowChain = false;
        break;
      case NodeType::BlendFilter:
        writeBlendFilter(static_cast<const BlendFilter*>(filter), shadowIndex, currentSource);
        shadowChain = false;
        break;
      case NodeType::NoiseFilter:
        writeNoiseFilter(static_cast<const NoiseFilter*>(filter), noiseIndex, currentSource);
        shadowChain = false;
        break;
      case NodeType::TextureFilter:
        writeTextureFilter(static_cast<const TextureFilter*>(filter), textureIndex, currentSource);
        shadowChain = false;
        break;
      default:
        shadowChain = false;
        break;
    }
  }
}

// LayerStyle emission mirrors the Filter pass so DropShadowStyle / InnerShadowStyle
// share the feMerge aggregation logic. BackgroundBlurStyle and GlassStyle are explicitly
// skipped because SVG has no portable backdrop-blur / glass primitive (the deprecated
// enable-background is not supported by modern renderers), so the layer keeps its base vector
// content and only the unsupported backdrop effect is dropped. NoiseStyle emits its SVG
// primitives and adds the result name to agg.aboveResults so it composites above the source in
// the final feMerge.
void SVGWriter::writeStyleList(const std::vector<LayerStyle*>& styles, int& shadowIndex,
                               ShadowAggregate& agg) {
  int noiseStyleIndex = 0;
  for (const auto* style : styles) {
    switch (style->nodeType()) {
      case NodeType::DropShadowStyle: {
        auto shadow = static_cast<const DropShadowStyle*>(style);
        auto result = writeDropShadowFragment(shadow->blurX, shadow->blurY, shadow->offsetX,
                                              shadow->offsetY, shadow->color, shadowIndex++, style,
                                              shadow->spread, "SourceAlpha");
        bool showBehind = shadow->showBehindLayer;
        if (_shadowOverrides != nullptr) {
          auto iter = _shadowOverrides->showBehind.find(style);
          if (iter != _shadowOverrides->showBehind.end()) {
            showBehind = iter->second;
          }
        }
        if (!showBehind) {
          std::string outside = result + "Outside";
          _defs->openElement("feComposite");
          _defs->addAttribute("in", result);
          _defs->addAttribute("in2", "SourceGraphic");
          _defs->addAttribute("operator", "out");
          _defs->addAttribute("result", outside);
          _defs->closeElementSelfClosing();
          result = std::move(outside);
        }
        agg.dropShadowResults.push_back(std::move(result));
        agg.needSourceGraphic = true;
        break;
      }
      case NodeType::InnerShadowStyle: {
        auto shadow = static_cast<const InnerShadowStyle*>(style);
        agg.innerShadowResults.push_back(writeInnerShadowFragment(
            shadow->blurX, shadow->blurY, shadow->offsetX, shadow->offsetY, shadow->color,
            shadowIndex++, style, shadow->spread, "SourceAlpha"));
        agg.needSourceGraphic = true;
        break;
      }
      case NodeType::NoiseStyle: {
        auto noise = static_cast<const NoiseStyle*>(style);
        auto result = writeNoiseStyle(noise, noiseStyleIndex);
        if (result.empty()) {
          break;
        }
        if (noise->blendMode != BlendMode::Normal) {
          auto modeStr = BlendModeToFEBlendString(noise->blendMode);
          if (modeStr) {
            std::string blendResult = result + "Blended";
            // NoiseStyle blends against SourceGraphic (not currentSource) because in the tgfx
            // runtime, LayerStyles execute before LayerFilters and blend against the original
            // layer content, not the filter chain output.
            _defs->openElement("feBlend");
            _defs->addAttribute("in", result);
            _defs->addAttribute("in2", "SourceGraphic");
            _defs->addAttribute("mode", modeStr);
            _defs->addAttribute("result", blendResult);
            _defs->closeElementSelfClosing();
            agg.aboveResults.push_back(blendResult);
          } else {
            agg.aboveResults.push_back(result);
          }
        } else {
          agg.aboveResults.push_back(result);
        }
        agg.needSourceGraphic = true;
        break;
      }
      case NodeType::BackgroundBlurStyle:
        // The backdrop blur needs pixels painted before this layer; SVG filters only see the
        // element they are attached to. Reported by writeFilterAndStyleDefs, which runs even when
        // every style is dropped.
        break;
      case NodeType::GlassStyle:
        // GlassStyle (frost / refraction / chromatic dispersion / edge lighting) samples and
        // optically distorts the backdrop via GPU shaders; SVG has no portable equivalent.
        // Skipped explicitly like BackgroundBlurStyle so the layer's base content still
        // renders and no wrong approximation is emitted.
        break;
      default:
        break;
    }
  }
}

std::string SVGWriter::mergeShadowIntoChain(const std::string& shadowResult,
                                            const std::string& source, bool shadowOnly) {
  if (shadowOnly) {
    return shadowResult;
  }
  std::string merged = shadowResult + "Over";
  _defs->openElement("feMerge");
  _defs->addAttribute("result", merged);
  _defs->closeElementStart();
  _defs->openElement("feMergeNode");
  _defs->addAttribute("in", shadowResult);
  _defs->closeElementSelfClosing();
  _defs->openElement("feMergeNode");
  _defs->addAttribute("in", source);
  _defs->closeElementSelfClosing();
  _defs->closeElement();
  return merged;
}

void SVGWriter::writeShadowMerge(const ShadowAggregate& agg, const std::string& currentSource,
                                 std::string* mergedSource) {
  bool hasShadows = !agg.dropShadowResults.empty() || !agg.innerShadowResults.empty();
  bool hasAbove = !agg.aboveResults.empty();
  if (!hasShadows && !hasAbove) {
    // No shadows and no above-layer styles (e.g. NoiseStyle). Upstream filters
    // may have reshaped the source (Blur, ColorMatrix, Blend). In that case the
    // chain already terminates in `currentSource`, which is the default implicit
    // output — nothing to merge.
    return;
  }
  bool multipleShadows = (agg.dropShadowResults.size() + agg.innerShadowResults.size()) > 1;
  if (!agg.needSourceGraphic && !multipleShadows) {
    // A single shadowOnly shadow is the staged output on its own, so a later filter stage must
    // consume that result rather than the untouched source.
    if (mergedSource != nullptr) {
      *mergedSource = agg.dropShadowResults.empty() ? agg.innerShadowResults.front()
                                                    : agg.dropShadowResults.front();
    }
    return;
  }
  _defs->openElement("feMerge");
  if (mergedSource != nullptr) {
    *mergedSource = "styled";
    _defs->addAttribute("result", *mergedSource);
  }
  _defs->closeElementStart();
  for (const auto& result : agg.dropShadowResults) {
    _defs->openElement("feMergeNode");
    _defs->addAttribute("in", result);
    _defs->closeElementSelfClosing();
  }
  if (agg.needSourceGraphic) {
    _defs->openElement("feMergeNode");
    // Use the chain's current source so upstream Blur / ColorMatrix / Blend
    // appear on top of the drop shadows rather than the original untouched
    // graphic.
    _defs->addAttribute("in", currentSource);
    _defs->closeElementSelfClosing();
  }
  for (const auto& result : agg.aboveResults) {
    _defs->openElement("feMergeNode");
    _defs->addAttribute("in", result);
    _defs->closeElementSelfClosing();
  }
  for (const auto& result : agg.innerShadowResults) {
    _defs->openElement("feMergeNode");
    _defs->addAttribute("in", result);
    _defs->closeElementSelfClosing();
  }
  _defs->closeElement();
}

std::string SVGWriter::writeFilterAndStyleDefs(const std::vector<LayerFilter*>& filters,
                                               const std::vector<LayerStyle*>& styles,
                                               const Layer* owner,
                                               const SVGShadowOverrides* overrides,
                                               const std::string* forcedFilterId,
                                               bool applyScrollRect) {
  if (filters.empty() && styles.empty()) {
    return {};
  }

  // BackgroundBlurStyle and GlassStyle are explicitly skipped (SVG has no portable
  // backdrop-blur / glass primitive). Check whether any other style will actually produce SVG
  // filter primitives so we don't emit an empty <filter> element, which would make the layer
  // invisible.
  bool hasEffectiveStyle = false;
  for (const auto* style : styles) {
    if (style->nodeType() == NodeType::BackgroundBlurStyle) {
      addWarning("BackgroundBlurStyle '" + style->id +
                 "' samples the backdrop; SVG has no equivalent, so the blur is dropped and the "
                 "layer's base content is kept.");
      continue;
    }
    if (style->nodeType() == NodeType::GlassStyle) {
      addWarning("GlassStyle '" + style->id +
                 "' samples the backdrop; SVG has no equivalent, so the glass effect is dropped "
                 "and the layer's base content is kept.");
      continue;
    }
    hasEffectiveStyle = true;
  }
  if (filters.empty() && !hasEffectiveStyle) {
    return {};
  }
  if (!styles.empty() && hasEffectiveStyle) {
    auto name = owner != nullptr && !owner->id.empty() ? owner->id : std::string("(unnamed)");
    addWarning("layer '" + name +
                   "' effects are not provably native: styles are emitted through the aggregated "
                   "SVG filter approximation.",
               "effect-plan-unsupported", SVGDiagnosticAction::Approximated, owner);
  }

  // Pre-scan all filters and styles to find the maximum extent the filter
  // region must cover beyond the source bounding box. Drop shadows expand
  // outward by ~3*stdDeviation + offset in each direction; blur filters
  // expand symmetrically by ~3*stdDeviation. Inner shadows and background
  // blur are clipped to the source and need no extra room.
  // Existing filters use percentage regions. Texture chains instead use the runtime's local
  // output bounds so displacement margins remain correct for small artwork.
  float marginLeft = 0;
  float marginRight = 0;
  float marginTop = 0;
  float marginBottom = 0;
  constexpr float BLUR_MULTIPLIER = 3.0f;
  // Chained shadows consume the previous stage's offset output, so their displacement and blur
  // accumulate across the chain instead of being measured one filter at a time.
  float accumulatedOffsetX = 0;
  float accumulatedOffsetY = 0;

  bool hasEffectiveTexture = false;
  for (const auto* filter : filters) {
    switch (filter->nodeType()) {
      case NodeType::BlurFilter: {
        auto blur = static_cast<const BlurFilter*>(filter);
        float ex = _animWriter.MaxChannelValue(blur, "blurX", blur->blurX) * BLUR_MULTIPLIER;
        float ey = _animWriter.MaxChannelValue(blur, "blurY", blur->blurY) * BLUR_MULTIPLIER;
        marginLeft = std::max(marginLeft, ex + accumulatedOffsetX);
        marginRight = std::max(marginRight, ex + accumulatedOffsetX);
        marginTop = std::max(marginTop, ey + accumulatedOffsetY);
        marginBottom = std::max(marginBottom, ey + accumulatedOffsetY);
        break;
      }
      case NodeType::DropShadowFilter: {
        auto shadow = static_cast<const DropShadowFilter*>(filter);
        float ex = _animWriter.MaxChannelValue(shadow, "blurX", shadow->blurX) * BLUR_MULTIPLIER;
        float ey = _animWriter.MaxChannelValue(shadow, "blurY", shadow->blurY) * BLUR_MULTIPLIER;
        // The region covers the whole animation, so both sides grow by the largest offset seen.
        float offsetX = _animWriter.MaxChannelMagnitude(shadow, "offsetX", shadow->offsetX);
        float offsetY = _animWriter.MaxChannelMagnitude(shadow, "offsetY", shadow->offsetY);
        accumulatedOffsetX += offsetX;
        accumulatedOffsetY += offsetY;
        marginLeft = std::max(marginLeft, ex + accumulatedOffsetX);
        marginRight = std::max(marginRight, ex + accumulatedOffsetX);
        marginTop = std::max(marginTop, ey + accumulatedOffsetY);
        marginBottom = std::max(marginBottom, ey + accumulatedOffsetY);
        break;
      }
      case NodeType::TextureFilter: {
        auto texture = static_cast<const TextureFilter*>(filter);
        hasEffectiveTexture |=
            !IsTextureFilterIdentity(texture->sizeX, texture->sizeY, texture->radius);
        break;
      }
      default:
        break;
    }
  }
  for (const auto* style : styles) {
    if (style->nodeType() == NodeType::DropShadowStyle) {
      auto shadow = static_cast<const DropShadowStyle*>(style);
      float ex = _animWriter.MaxChannelValue(shadow, "blurX", shadow->blurX) * BLUR_MULTIPLIER;
      float ey = _animWriter.MaxChannelValue(shadow, "blurY", shadow->blurY) * BLUR_MULTIPLIER;
      float offsetX = _animWriter.MaxChannelMagnitude(shadow, "offsetX", shadow->offsetX);
      float offsetY = _animWriter.MaxChannelMagnitude(shadow, "offsetY", shadow->offsetY);
      // A positive spread dilates the silhouette, so it grows the region by the same amount.
      float spread =
          std::max(0.0f, _animWriter.MaxChannelMagnitude(shadow, "spread", shadow->spread));
      marginLeft = std::max(marginLeft, ex + offsetX + spread);
      marginRight = std::max(marginRight, ex + offsetX + spread);
      marginTop = std::max(marginTop, ey + offsetY + spread);
      marginBottom = std::max(marginBottom, ey + offsetY + spread);
    }
  }

  // The margins above are pixels, while the SVG filter region is expressed as a percentage of the
  // layer bounds. Convert with the actual box size so a small element with a large blur is not
  // clipped; 50% stays as the floor for the common case.
  Rect ownerBounds = owner != nullptr ? owner->layoutBounds() : Rect{};
  float boxWidth = ownerBounds.width;
  float boxHeight = ownerBounds.height;
  float pctLeft = boxWidth > 0 ? std::max(50.0f, std::ceil(marginLeft / boxWidth * 100.0f)) : 50.0f;
  float pctRight =
      boxWidth > 0 ? std::max(50.0f, std::ceil(marginRight / boxWidth * 100.0f)) : 50.0f;
  float pctTop = boxHeight > 0 ? std::max(50.0f, std::ceil(marginTop / boxHeight * 100.0f)) : 50.0f;
  float pctBottom =
      boxHeight > 0 ? std::max(50.0f, std::ceil(marginBottom / boxHeight * 100.0f)) : 50.0f;

  if (hasEffectiveTexture && owner != nullptr) {
    addWarning("layer '" + (owner->id.empty() ? std::string("(unnamed)") : owner->id) +
               "' uses an feTurbulence approximation for TextureFilter; rendered pixels may "
               "differ from the native PAGX output.");
  }

  std::string filterId = forcedFilterId != nullptr && !forcedFilterId->empty()
                             ? *forcedFilterId
                             : generateId("filter");
  _defs->openElement("filter");
  _defs->addAttribute("id", filterId);
  tgfx::Rect textureBounds = {};
  if (hasEffectiveTexture && owner != nullptr) {
    auto& buildResult = ensureBuildResult();
    auto layerIt = buildResult.layerMap.find(owner);
    if (layerIt != buildResult.layerMap.end() && layerIt->second != nullptr) {
      textureBounds = layerIt->second->getBounds(layerIt->second.get());
      if (applyScrollRect && owner->hasScrollRect) {
        // The SVG scrollRect wrapper shifts content to (-scrollRect.x, -scrollRect.y) before the
        // filter is applied, so the userSpaceOnUse region must use the same local origin.
        textureBounds.offset(-owner->scrollRect.x, -owner->scrollRect.y);
      }
    }
  }
  if (!textureBounds.isEmpty()) {
    // Absolute bounds keep displacement in local units even when layout and artwork sizes differ.
    _defs->addAttribute("filterUnits", "userSpaceOnUse");
    _defs->addRequiredAttribute("x", textureBounds.left);
    _defs->addRequiredAttribute("y", textureBounds.top);
    _defs->addRequiredAttribute("width", textureBounds.width());
    _defs->addRequiredAttribute("height", textureBounds.height());
  } else {
    _defs->addAttribute("x", "-" + FloatToString(pctLeft) + "%");
    _defs->addAttribute("y", "-" + FloatToString(pctTop) + "%");
    _defs->addAttribute("width", FloatToString(100.0f + pctLeft + pctRight) + "%");
    _defs->addAttribute("height", FloatToString(100.0f + pctTop + pctBottom) + "%");
  }
  _defs->addAttribute("color-interpolation-filters", "sRGB");
  _defs->closeElementStart();

  int shadowIndex = 0;
  ShadowAggregate agg;
  std::string currentSource = "SourceGraphic";
  _shadowOverrides = const_cast<SVGShadowOverrides*>(overrides);
  // Below / Above styles act on the un-filtered content, so they run first and expose their
  // merged result; the authored filter list then consumes that complete staged output.
  std::string mergedSource = currentSource;
  writeStyleList(styles, shadowIndex, agg);
  writeShadowMerge(agg, currentSource, &mergedSource);
  currentSource = mergedSource;
  writeFilterList(filters, shadowIndex, currentSource);
  _shadowOverrides = nullptr;

  _defs->closeElement();  // </filter>
  return filterId;
}

//==============================================================================
// SVGWriter – native effect defs
//==============================================================================

// A playing effect channel must land on an emitted primitive attribute; dropping it silently would
// freeze the source animation without an equivalent SVG track.

bool SVGWriter::scrollRectNeedsClip(const Layer* layer) const {
  return layer != nullptr && layer->hasScrollRect;
}

//==============================================================================
// SVGWriter – mask / clip-path defs
//==============================================================================

Matrix SVGWriter::accumulatedLayerMatrix(const Layer* layer) {
  std::vector<const Layer*> chain = {};
  std::unordered_set<const Layer*> guard = {};
  const Layer* current = layer;
  while (current != nullptr && guard.insert(current).second) {
    chain.push_back(current);
    current = findLayerParent(current);
  }
  Matrix result = {};
  for (auto iter = chain.rbegin(); iter != chain.rend(); ++iter) {
    result = result * BuildLayerMatrix(*iter);
  }
  return result;
}

Matrix SVGWriter::maskRelativeMatrix(const Layer* maskLayer, const Layer* owner) {
  if (owner == nullptr) {
    return BuildLayerMatrix(maskLayer);
  }
  // The mask body lives in the owner's parent space: Layer::getMaskData evaluates
  // mask->getRelativeMatrix3D(owner), which excludes the owner's own matrix.
  auto* ownerParent = findLayerParent(owner);
  Matrix space = ownerParent != nullptr ? accumulatedLayerMatrix(ownerParent) : Matrix{};
  return InvertAffineMatrix(space) * accumulatedLayerMatrix(maskLayer);
}

std::string SVGWriter::writeMaskOrClipDef(const Layer* maskLayer, const Layer* owner,
                                          MaskType maskType) {
  // Reuse a previously-emitted def for the same (maskLayer, maskType). Without this cache, a
  // single mask Layer referenced by N owners produces N `<mask>` (or `<clipPath>`) elements
  // with the same id in <defs>, which is undefined per the SVG spec — browsers typically use
  // the first and silently ignore the rest, but a regression that changes emission order would
  // re-wire all owners to a different copy.
  //
  // MaskType participates in the key because the three values map to materially different SVG
  // output: Alpha and Luminance both emit `<mask>` but differ in `mask-type` (alpha channel vs
  // luminance, the SVG default), while Contour emits `<clipPath>` (geometry-only inside/outside
  // test). Without keying on MaskType, the second reference for a layer used in two roles
  // would silently inherit the first role's def — a luminance owner would render an alpha
  // mask, or a contour owner would receive a path mask — with no warning.
  bool isClipPath = (maskType == MaskType::Contour);
  const char* tag = isClipPath ? "clipPath" : "mask";
  const char* idPrefix = isClipPath ? "clip" : "mask";
  ContentWriter writer =
      isClipPath ? &SVGWriter::writeClipPathContent : &SVGWriter::writeMaskContent;

  SVGWriterContext::MaskDefKey key{maskLayer, maskType, maskSpaceKey(owner), currentScopePath()};
  auto cached = _context->emittedMaskDefs.find(key);
  if (cached != _context->emittedMaskDefs.end()) {
    return cached->second;
  }
  // Mask layers are referenced through Layer::mask and are not part of doc.layers, so the document
  // layout pass never measures them. Measure the mask subtree here; otherwise its geometry resolves
  // to a zero preferred size and the mask body is emitted empty.
  auto* layoutMask = static_cast<LayoutNode*>(const_cast<Layer*>(maskLayer));
  layoutMask->updateSize(_layoutContext);
  // Bound mask roots are active even when authored hidden and forced visible at runtime.
  auto features = ProbeLayerFeaturesForSVG(maskLayer, true);
  tgfx::Rect bakedBounds = {};
  std::string bakedHref;
  bool baked = false;
  if (!isClipPath && _bakeUnsupported && features.hasTextureFilterUnsupportedChain) {
    const auto* maskInstance = actualMask(owner);
    const auto* plan = _animWriter.plan();
    const std::string maskScope =
        maskInstance != nullptr ? maskInstance->instancePath : currentScopePath();
    const bool animated =
        plan != nullptr &&
        (HasNodeAnimationInScope(_animWriter, plan, maskScope, maskLayer) ||
         (maskInstance != nullptr &&
          HasNestedCompositionAnimation(_animWriter, plan, maskInstance->layerPath, maskLayer)));
    if (animated) {
      addWarning("mask '" + (maskLayer->id.empty() ? std::string("(unnamed)") : maskLayer->id) +
                     "' is animated and uses an SVG-unsupported TextureFilter chain; "
                     "PreserveAppearance cannot bake without freezing the animation.",
                 "unsupported-feature", SVGDiagnosticAction::Rejected, maskLayer);
      _rejected = true;
      return {};
    }
    baked = renderLayerAsImage(maskLayer, ExternalMaskMode::Release, &bakedBounds, &bakedHref);
  }
  // When `maskLayer->id` is non-empty, the same layer used under multiple MaskType values
  // would otherwise produce colliding def ids (e.g. one `<mask id="m">` and one
  // `<clipPath id="m">`). Suffix the layer id with a MaskType-specific tag so each
  // (layer, maskType) pair has a unique element id in <defs>, regardless of whether the
  // layer carries a user-assigned id.
  if (!_context->emittingMaskDefs.insert(key).second) {
    addWarning("mask '" + (maskLayer->id.empty() ? std::string("(unnamed)") : maskLayer->id) +
               "' participates in a mask cycle; the inner reference is dropped.");
    return {};
  }
  std::string defId;
  if (maskLayer->id.empty()) {
    defId = generateId(idPrefix);
  } else {
    std::string desired = maskLayer->id;
    switch (maskType) {
      case MaskType::Alpha:
        desired += "_a";
        break;
      case MaskType::Luminance:
        desired += "_l";
        break;
      case MaskType::Contour:
        desired += "_c";
        break;
    }
    defId = _context->uniqueDefinitionId(desired, idPrefix);
  }
  // A mask body can itself be masked. The inner def must exist before the outer <mask> start tag
  // is written, because a def cannot be nested inside another def's body.
  std::string nestedMaskId = {};
  if (!baked && !isClipPath && hasValidMask(maskLayer)) {
    nestedMaskId = writeMaskDef(maskLayer->mask, maskLayer, maskLayer->maskType);
    if (_rejected) {
      _context->emittingMaskDefs.erase(key);
      return {};
    }
  }
  _defs->openElement(tag);
  _defs->addAttribute("id", defId);
  if (baked) {
    _defs->addAttribute("maskUnits", "userSpaceOnUse");
    _defs->addRequiredAttribute("x", bakedBounds.left);
    _defs->addRequiredAttribute("y", bakedBounds.top);
    _defs->addRequiredAttribute("width", bakedBounds.width());
    _defs->addRequiredAttribute("height", bakedBounds.height());
  }
  if (maskType == MaskType::Alpha) {
    _defs->addAttribute("style", "mask-type:alpha");
  }
  _defs->closeElementStart();
  std::string paintDefsStr;
  if (baked) {
    _defs->openElement("image");
    _defs->addAttribute("href", bakedHref);
    _defs->addRequiredAttribute("x", bakedBounds.left);
    _defs->addRequiredAttribute("y", bakedBounds.top);
    _defs->addRequiredAttribute("width", bakedBounds.width());
    _defs->addRequiredAttribute("height", bakedBounds.height());
    _defs->closeElementSelfClosing();
  } else {
    if (features.hasTextureFilterUnsupportedChain && (!_bakeUnsupported || isClipPath)) {
      addWarning("mask layer '" +
                 (maskLayer->id.empty() ? std::string("(unnamed)") : maskLayer->id) +
                 "' uses SVG-unsupported features and remains a best-effort vector mask.");
    }
    SVGBuilder paintDefs(true, _indentSpaces, 0, 4096, _context->xmlBudget);
    SVGWriter nestedWriter(&paintDefs, _context, _indentSpaces, _convertTextToPath, _layoutContext,
                           _doc, _bakeUnsupported, _rasterScale, _warnings, _animWriter.plan(),
                           _rejectUnsupported, _animationStrict, _diagnostics, _budget,
                           _nativeText);
    nestedWriter._maskContentTransform = maskRelativeMatrix(maskLayer, owner);
    nestedWriter._nestedMaskRef = nestedMaskId;
    nestedWriter._clipPathContent = isClipPath;
    nestedWriter._definitionBody = true;
    nestedWriter.BeginLayerInstance(currentScopePath());
    (nestedWriter.*writer)(*_defs, maskLayer);
    nestedWriter.EndLayerInstance();
    _rejected = _rejected || nestedWriter.rejected();
    paintDefsStr = paintDefs.release();
  }
  _defs->closeElement();
  if (!paintDefsStr.empty()) {
    _defs->addRawContent(paintDefsStr);
  }
  _context->emittedMaskDefs[key] = defId;
  _context->emittingMaskDefs.erase(key);
  return defId;
}

static bool LayerContentsHaveEffects(const Layer* layer);
static bool LayerHasExcludeChildEffectsStyle(const Layer* layer);

void SVGWriter::writeMaskContent(SVGBuilder& out, const Layer* layer) {
  if (layer == nullptr) {
    return;
  }
  std::string filterId;
  if (!layer->filters.empty() || !layer->styles.empty()) {
    const bool hasTextureFilter =
        std::any_of(layer->filters.begin(), layer->filters.end(), IsTextureFilterNode);
    const bool excludeChildEffectsInputs =
        LayerHasExcludeChildEffectsStyle(layer) && LayerContentsHaveEffects(layer);
    if (excludeChildEffectsInputs) {
      addWarning("mask layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' uses excludeChildEffects with child effects that cannot be separated "
                     "into an independent vector contour input; the style is dropped from the "
                     "mask.",
                 "style-exclude-child-effects", SVGDiagnosticAction::Dropped, layer);
      if (!layer->filters.empty()) {
        filterId = writeFilterAndStyleDefs(layer->filters, {}, layer, nullptr, nullptr, false);
      }
    } else if (hasTextureFilter) {
      filterId =
          writeFilterAndStyleDefs(layer->filters, layer->styles, layer, nullptr, nullptr, false);
    } else {
      auto& emitter = documentEmitterForScope();
      filterId = emitter.writeLayerEffectDefs(layer, false);
      if (emitter.failed()) {
        _rejected = true;
      }
    }
  }
  const char* blendStr =
      layer->blendMode != BlendMode::Normal ? BlendModeToSVGString(layer->blendMode) : nullptr;
  std::string transform = MatrixToSVGTransform(_maskContentTransform);
  bool needsWrapper = !transform.empty() || layer->alpha < 1.0f || !filterId.empty() ||
                      blendStr != nullptr || !_nestedMaskRef.empty();
  if (needsWrapper) {
    out.openElement("g");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    if (layer->alpha < 1.0f) {
      out.addAttribute("opacity", CssFloatToString(layer->alpha));
    }
    if (blendStr != nullptr) {
      out.addAttribute("style", std::string("mix-blend-mode:") + blendStr);
    }
    if (!filterId.empty()) {
      out.addAttribute("filter", "url(#" + filterId + ")");
    }
    if (!_nestedMaskRef.empty()) {
      out.addAttribute("mask", "url(#" + _nestedMaskRef + ")");
    }
    out.closeElementStart();
  }
  if (layer->composition != nullptr) {
    for (const auto* compLayer : layer->composition->layers) {
      if (compLayer != nullptr) {
        writeLayer(out, compLayer);
      }
    }
  } else {
    auto& emitter = documentEmitterForScope();
    _animWriter.SetTransformExtent(layerTransformExtent(layer));
    emitter.writeMaskLayerContents(out, layer, Matrix{});
    if (emitter.failed()) {
      _rejected = true;
    }
  }
  for (const auto* child : layer->children) {
    writeLayer(out, child);
  }
  if (needsWrapper) {
    out.closeElement();
  }
}

static bool MaskElementsHaveStroke(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Stroke:
        return true;
      case NodeType::Group:
        if (MaskElementsHaveStroke(static_cast<const Group*>(element)->elements)) {
          return true;
        }
        break;
      case NodeType::TextBox:
        if (MaskElementsHaveStroke(static_cast<const TextBox*>(element)->elements)) {
          return true;
        }
        break;
      default:
        break;
    }
  }
  return false;
}

// True when a contour mask paints only strokes. A clipPath samples filled area, so such a mask
// has to be emitted as an alpha mask that keeps the stroke ring.
// A contour mask only equals its clip region when every painter is a fill. Any stroke adds a ring
// outside the fill area, which <clipPath> cannot express, so those masks need an alpha <mask>.
static bool ContourMaskNeedsAlpha(const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  bool hasStroke = MaskElementsHaveStroke(layer->contents);
  for (const auto* child : layer->children) {
    if (child == nullptr) {
      continue;
    }
    hasStroke = hasStroke || MaskElementsHaveStroke(child->contents);
  }
  return hasStroke;
}

void SVGWriter::writeClipPathContent(SVGBuilder& out, const Layer* layer) {
  // Only fill-only contour masks reach this path; any stroke ring is routed through an alpha
  // <mask> instead, because a clip region cannot include it.
  // _maskContentTransform already includes the mask layer's own matrix, so the root layer is
  // emitted with it directly and children keep accumulating their own transforms.
  writeDocumentClipPathContent(out, layer, _maskContentTransform);
  for (const auto* child : layer->children) {
    writeClipPathContentRecursive(out, child, _maskContentTransform);
  }
}

void SVGWriter::writeClipPathContentRecursive(SVGBuilder& out, const Layer* layer,
                                              const Matrix& parentMatrix) {
  Matrix layerMatrix = BuildLayerMatrix(layer);
  Matrix combined = parentMatrix * layerMatrix;

  writeDocumentClipPathContent(out, layer, combined);
  // The contour root keeps its own alpha, but a hidden or fully transparent descendant covers
  // nothing and must not enlarge the clip region.
  for (const auto* child : layer->children) {
    if (child == nullptr || !child->visible || child->alpha <= 0) {
      continue;
    }
    writeClipPathContentRecursive(out, child, combined);
  }
}
void SVGWriter::writeDocumentClipPathContent(SVGBuilder& out, const Layer* layer,
                                             const Matrix& transform) {
  if (layer == nullptr) {
    return;
  }
  if (layer->composition != nullptr) {
    for (const auto* compLayer : layer->composition->layers) {
      if (compLayer != nullptr) {
        writeClipPathContentRecursive(out, compLayer, transform);
      }
    }
    return;
  }
  auto& emitter = ensureDocumentEmitter();
  emitter.setInstancePath(currentScopePath());
  emitter.setClipPathContent(true);
  emitter.setDefinitionBody(true);
  emitter.setLayerPath(_currentLayerPath);
  _animWriter.SetTransformExtent(layerTransformExtent(layer));
  emitter.writeClipPathLayerContents(out, layer, transform);
  if (emitter.failed()) {
    _rejected = true;
  }
}

std::string SVGWriter::writeMaskDef(const Layer* maskLayer, const Layer* owner, MaskType maskType) {
  // Cross-parent placement is handled by maskRelativeMatrix, so no divergence warning is needed.
  return writeMaskOrClipDef(maskLayer, owner, maskType);
}

std::string SVGWriter::writeClipPathDef(const Layer* maskLayer, const Layer* owner) {
  return writeMaskOrClipDef(maskLayer, owner, MaskType::Contour);
}

const Layer* SVGWriter::findLayerParent(const Layer* layer) const {
  if (layer == nullptr || _context->sceneFrame == nullptr) {
    return nullptr;
  }
  const auto* instance = scopedLayer(layer);
  if (instance == nullptr || instance->parentLayer >= _context->sceneFrame->layers.size()) {
    return nullptr;
  }
  return _context->sceneFrame->layers[instance->parentLayer].source;
}

std::string SVGWriter::maskSpaceKey(const Layer* owner) const {
  if (owner == nullptr || _context->sceneFrame == nullptr) {
    return {};
  }
  const auto* instance = scopedLayer(owner);
  if (instance == nullptr) {
    return {};
  }
  if (instance->parentLayer < _context->sceneFrame->layers.size()) {
    return _context->sceneFrame->layers[instance->parentLayer].layerPath;
  }
  return "root:" + instance->instancePath;
}

bool SVGWriter::isMaskOwner(const Layer* layer) const {
  if (layer == nullptr || _context->sceneFrame == nullptr) {
    return false;
  }
  // Every actual copy of this authored node in the current scope must be consumed as a mask; a
  // copy that another layer still paints stays visible. The lookup cannot depend on the current
  // layer path because callers test children before descending into them.
  bool found = false;
  const auto& layers = _context->sceneFrame->layers;
  for (size_t candidateIndex = 0; candidateIndex < layers.size(); ++candidateIndex) {
    const auto& candidate = layers[candidateIndex];
    if (candidate.source != layer || candidate.runtimeLayer == nullptr ||
        candidate.instancePath != currentScopePath()) {
      continue;
    }
    found = true;
    bool usedAsMask = false;
    for (const auto& owner : layers) {
      if (owner.instancePath == candidate.instancePath && owner.runtimeLayer != nullptr &&
          owner.maskLayer == candidateIndex) {
        usedAsMask = true;
        break;
      }
    }
    if (!usedAsMask) {
      return false;
    }
  }
  return found;
}

const SVGDocumentSceneLayer* SVGWriter::actualMask(const Layer* owner) const {
  const auto* instance = scopedLayer(owner);
  if (instance == nullptr || _context->sceneFrame == nullptr ||
      instance->maskLayer >= _context->sceneFrame->layers.size()) {
    return nullptr;
  }
  const auto* mask = &_context->sceneFrame->layers[instance->maskLayer];
  return mask->runtimeLayer != nullptr && _context->sceneFrame->root->contains(mask->runtimeLayer)
             ? mask
             : nullptr;
}

bool SVGWriter::hasValidMask(const Layer* layer) const {
  const auto* instance = scopedLayer(layer);
  if (instance == nullptr || instance->runtimeLayer == nullptr || _context->sceneFrame == nullptr ||
      _context->sceneFrame->root == nullptr ||
      instance->maskLayer >= _context->sceneFrame->layers.size()) {
    return false;
  }
  auto mask = _context->sceneFrame->layers[instance->maskLayer].runtimeLayer;
  bool valid = mask != nullptr && mask != instance->runtimeLayer && mask->visible() &&
               _context->sceneFrame->root->contains(instance->runtimeLayer) &&
               _context->sceneFrame->root->contains(mask);
  return valid;
}

// A layer whose author tree paints exactly one drawable keeps group opacity equivalent to applying
// the alpha to that single draw. Groups, TextBoxes, Repeaters and merged paths can paint several
// times, so they are never treated as a single draw.
static bool LayerPaintsAtMostOnce(const Layer* layer) {
  if (layer == nullptr || !layer->children.empty() || layer->composition != nullptr) {
    return false;
  }
  size_t draws = 0;
  for (const auto* element : layer->contents) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Polystar:
      case NodeType::Text:
        ++draws;
        break;
      case NodeType::Fill:
      case NodeType::Stroke:
      case NodeType::SolidColor:
      case NodeType::LinearGradient:
      case NodeType::RadialGradient:
      case NodeType::ConicGradient:
      case NodeType::DiamondGradient:
      case NodeType::ImagePattern:
      case NodeType::Image:
      case NodeType::TrimPath:
      case NodeType::RoundCorner:
        break;
      default:
        return false;
    }
    if (draws > 1) {
      return false;
    }
  }
  return draws == 1;
}

bool SVGWriter::needsLayerIsolation(const Layer* layer) const {
  if (layer == nullptr) {
    return false;
  }
  return !layer->filters.empty() || !layer->styles.empty() ||
         layer->blendMode != BlendMode::Normal ||
         (hasValidMask(layer) && layer->maskType != MaskType::Contour);
}

//==============================================================================
// SVGWriter – fill / stroke attribute helpers
//==============================================================================

void SVGWriter::applyFloodColor(const Color& color, const Node* owner, const char* channelName) {
  _defs->addAttribute("flood-color", ColorToSVGString(color));
  if (color.alpha < 1.0f) {
    _defs->addAttribute("flood-opacity", CssFloatToString(color.alpha));
  }
  bool animated = owner != nullptr && channelName != nullptr &&
                  _animWriter.HasFloodColorAnimates(owner, channelName);
  if (animated) {
    // A CSS declaration would bypass the SMIL track, so the static style is skipped; the track
    // carries sRGB values and any wide-gamut loss is reported by the caller.
    _defs->closeElementStart();
    _animWriter.WriteFloodColorAnimates(*_defs, owner, channelName);
    _defs->closeElement();
    return;
  }
  if (color.colorSpace == ColorSpace::DisplayP3) {
    std::string style;
    style.reserve(120);
    style += "flood-color:";
    style += ColorToSVGString(color);
    style += ";flood-color:";
    style += ColorToDisplayP3String(color);
    style += ";flood-opacity:";
    style += CssFloatToString(color.alpha);
    style += ';';
    _defs->addAttribute("style", style);
  }
  _defs->closeElementSelfClosing();
}

const LayerBuildResult& SVGWriter::ensureBuildResult() {
  _buildResult.layerMap.clear();
  _buildResult.root = _context->sceneFrame == nullptr ? nullptr : _context->sceneFrame->root;
  if (_context->sceneFrame != nullptr) {
    for (const auto& layer : _context->sceneFrame->layers) {
      if (layer.instancePath == currentScopePath()) {
        _buildResult.layerMap.emplace(layer.source, layer.runtimeLayer);
      }
    }
  }
  return _buildResult;
}

namespace {

class LayerScrollRectGuard {
 public:
  LayerScrollRectGuard(const std::shared_ptr<tgfx::Layer>& layer, bool clear)
      : _layer(layer), _saved(layer != nullptr ? layer->scrollRect() : tgfx::Rect::MakeEmpty()),
        _active(clear && layer != nullptr && !_saved.isEmpty()) {
    if (_active) {
      _layer->setScrollRect(tgfx::Rect::MakeEmpty());
    }
  }

  ~LayerScrollRectGuard() {
    if (_active) {
      _layer->setScrollRect(_saved);
    }
  }

  LayerScrollRectGuard(const LayerScrollRectGuard&) = delete;
  LayerScrollRectGuard& operator=(const LayerScrollRectGuard&) = delete;

 private:
  std::shared_ptr<tgfx::Layer> _layer = nullptr;
  tgfx::Rect _saved = {};
  bool _active = false;
};

}  // namespace

bool SVGWriter::renderLayerAsImage(const Layer* layer, ExternalMaskMode maskMode,
                                   tgfx::Rect* bounds, std::string* href) {
  if (layer == nullptr || bounds == nullptr || href == nullptr) {
    return false;
  }
  const auto failureAction =
      maskMode == ExternalMaskMode::Release || (!_rejectUnsupported && !_bakeUnsupported)
          ? SVGDiagnosticAction::Dropped
          : SVGDiagnosticAction::Rejected;
  auto& buildResult = ensureBuildResult();
  auto layerIt = buildResult.layerMap.find(layer);
  if (layerIt == buildResult.layerMap.end() || layerIt->second == nullptr) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has no entry in the LayerBuilder map.",
               "bake-unavailable", failureAction, layer);
    return false;
  }
  auto tgfxLayer = layerIt->second;
  // The <image> is emitted into `out`, which is the parent <g>'s body — that <g>'s transform
  // chain already equals the ancestor transforms up to the target layer's parent. Compute the
  // bounds and render the PNG in that parent coordinate space so the <image>'s x/y/width/height
  // are naturally correct inside the parent <g>. Falls back to the document root when the layer
  // has no parent (e.g. top-level layers attached directly to root — parent equals root there,
  // so the behavior matches).
  auto coordinateSpace =
      tgfxLayer->parent() != nullptr ? tgfxLayer->parent() : buildResult.root.get();
  // Mask sources ignore their own scrollRect in the native and vector paths. Clear it while
  // rasterizing a mask source so its image covers the same content as <mask>/<clipPath>.
  LayerScrollRectGuard scrollRectGuard(tgfxLayer, maskMode == ExternalMaskMode::Release);
  // Compute the on-canvas placement bounds in the same coordinate space and with the same
  // scrollRect intersection that RenderMaskedLayer applies internally, so the <image>'s x/y/w/h
  // exactly cover the rasterized PNG's pixel region. Without intersecting scrollRect here the
  // <image> would be placed at the unclipped layer bounds while the PNG carries scrollRect-clipped
  // pixels, leaking transparent borders outside the visible window.
  auto renderedBounds = ComputeRasterizedLayerBoundsInSpace(tgfxLayer, coordinateSpace);
  if (renderedBounds.isEmpty()) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has content but reported empty raster bounds.",
               "bake-unavailable", failureAction, layer);
    return false;
  }
  renderedBounds.roundOut();
  auto pixelScale = _rasterScale;
  double pixelWidth = std::ceil(static_cast<double>(renderedBounds.width()) * pixelScale);
  double pixelHeight = std::ceil(static_cast<double>(renderedBounds.height()) * pixelScale);
  // Edge and int range are checked before the cast: a huge finite double would otherwise make the
  // conversion itself undefined.
  if (!std::isfinite(pixelWidth) || !std::isfinite(pixelHeight) || pixelWidth < 1 ||
      pixelHeight < 1 || pixelWidth > static_cast<double>(_budget.maxRasterEdge) ||
      pixelHeight > static_cast<double>(_budget.maxRasterEdge) ||
      pixelWidth > static_cast<double>(std::numeric_limits<int>::max()) ||
      pixelHeight > static_cast<double>(std::numeric_limits<int>::max())) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has non-finite or oversized raster dimensions.",
               "bake-unavailable", failureAction, layer);
    return false;
  }
  auto width = static_cast<int>(pixelWidth);
  auto height = static_cast<int>(pixelHeight);
  ImageResourceLimits limits = {};
  limits.maxPixels = _context->budget != nullptr
                         ? _context->budget->remaining(SVGBudgetKind::RasterPixels)
                         : _budget.maxRasterPixels;
  limits.maxEncodedBytes = _context->budget != nullptr
                               ? _context->budget->remaining(SVGBudgetKind::EncodedBytes)
                               : _budget.maxEncodedBytes;
  limits.maxPixelBytes = limits.maxPixels > std::numeric_limits<size_t>::max() / 4
                             ? std::numeric_limits<size_t>::max()
                             : limits.maxPixels * 4;
  if (!CheckImageResourceBudget(width, height, limits, true)) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' exceeds the shared raster budget.",
               "budget-exceeded", SVGDiagnosticAction::Rejected, layer);
    if (_context->budget != nullptr) {
      _context->budget->reject("budget exceeded: maxRasterPixels", currentScopePath(), layer);
    }
    return false;
  }
  size_t encodedBound = 0;
  if (!GetImagePNGEncodingBound(width, height, &encodedBound)) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has an unrepresentable PNG encoding bound.",
               "bake-unavailable", failureAction, layer);
    return false;
  }
  if (_context->budget != nullptr &&
      (!_context->budget->consume(SVGBudgetKind::RasterPixels,
                                  static_cast<size_t>(width) * static_cast<size_t>(height)) ||
       !_context->budget->consume(SVGBudgetKind::EncodedBytes, encodedBound))) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' exceeds the shared raster budget.",
               "budget-exceeded", SVGDiagnosticAction::Rejected, layer);
    return false;
  }
  auto pngData = RenderMaskedLayer(&_gpu, buildResult.root, tgfxLayer, coordinateSpace,
                                   renderedBounds, pixelScale, maskMode);
  if (!pngData || pngData->size() == 0) {
    addWarning("rasterize failed: PNG bake for layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' produced no pixel data.",
               "bake-failed", failureAction, layer);
    return false;
  }
  if (_context->budget != nullptr && encodedBound > pngData->size()) {
    _context->budget->release(SVGBudgetKind::EncodedBytes, encodedBound - pngData->size());
  }
  *bounds = renderedBounds;
  *href = "data:image/png;base64," + Base64Encode(pngData->bytes(), pngData->size());
  return true;
}

SVGWriter::RasterizeResult SVGWriter::rasterizeLayerAsImage(SVGBuilder& out, const Layer* layer) {
  auto& buildResult = ensureBuildResult();
  auto layerIt = buildResult.layerMap.find(layer);
  if (layerIt != buildResult.layerMap.end() && layerIt->second != nullptr &&
      layer->contents.empty() && layer->children.empty() && layer->composition == nullptr) {
    auto coordinateSpace =
        layerIt->second->parent() != nullptr ? layerIt->second->parent() : buildResult.root.get();
    if (ComputeRasterizedLayerBoundsInSpace(layerIt->second, coordinateSpace).isEmpty()) {
      return RasterizeResult::ValidEmpty;
    }
  }
  tgfx::Rect bounds = {};
  std::string href;
  if (!renderLayerAsImage(layer, ExternalMaskMode::Preserve, &bounds, &href)) {
    return RasterizeResult::Failed;
  }
  out.openElement("image");
  out.addAttribute("href", href);
  // The bake renders the layer in isolation, so the blend against the real backdrop has to be
  // applied again when the patch is composited back.
  if (layer->blendMode != BlendMode::Normal) {
    auto blendStr = BlendModeToSVGString(layer->blendMode);
    if (blendStr != nullptr) {
      out.addAttribute("style", std::string("mix-blend-mode:") + blendStr);
    }
  }
  out.addRequiredAttribute("x", bounds.left);
  out.addRequiredAttribute("y", bounds.top);
  out.addRequiredAttribute("width", bounds.width());
  out.addRequiredAttribute("height", bounds.height());
  out.closeElementSelfClosing();
  return RasterizeResult::Baked;
}

static bool LayerHasDirectBackdropStyle(const Layer* layer);

static bool DocumentCompositeLayerRendered(const tgfx::Layer* layer) {
  for (auto* current = layer; current != nullptr; current = current->parent()) {
    if (!current->visible() || !(current->alpha() > 0.0f)) {
      return false;
    }
  }
  return layer != nullptr;
}

static bool FrameHasActiveBackdropStyle(const SVGDocumentSceneFrame* frame,
                                        const SVGAnimationPlan* animation) {
  if (frame == nullptr) {
    return false;
  }
  for (const auto& entry : frame->layers) {
    if (!LayerHasDirectBackdropStyle(entry.source)) {
      continue;
    }
    if (DocumentCompositeLayerRendered(entry.runtimeLayer.get())) {
      return true;
    }
    if (animation != nullptr &&
        animation->BindingsFor(entry.instancePath, entry.source) != nullptr) {
      return true;
    }
  }
  return false;
}

static SVGBudget DocumentCompositeBudgetLimits(const std::shared_ptr<SVGExportBudget>& shared) {
  SVGBudget limits = shared->limits;
  limits.maxGeneratedElements = shared->remaining(SVGBudgetKind::GeneratedElements);
  limits.maxGeometryPoints = shared->remaining(SVGBudgetKind::GeometryPoints);
  limits.maxGlyphs = shared->remaining(SVGBudgetKind::Glyphs);
  limits.maxTotalSamples = shared->remaining(SVGBudgetKind::Samples);
  limits.maxRasterPixels = shared->remaining(SVGBudgetKind::RasterPixels);
  limits.maxEncodedBytes = shared->remaining(SVGBudgetKind::EncodedBytes);
  return limits;
}

static bool CommitDocumentCompositeBudget(const std::shared_ptr<SVGExportBudget>& shared,
                                          const SVGExportBudget& local) {
  return shared->consume(SVGBudgetKind::GeneratedElements,
                         local.used(SVGBudgetKind::GeneratedElements)) &&
         shared->consume(SVGBudgetKind::GeometryPoints,
                         local.used(SVGBudgetKind::GeometryPoints)) &&
         shared->consume(SVGBudgetKind::Glyphs, local.used(SVGBudgetKind::Glyphs)) &&
         shared->consume(SVGBudgetKind::Samples, local.used(SVGBudgetKind::Samples)) &&
         shared->consume(SVGBudgetKind::RasterPixels, local.used(SVGBudgetKind::RasterPixels)) &&
         shared->consume(SVGBudgetKind::EncodedBytes, local.used(SVGBudgetKind::EncodedBytes));
}

void SVGWriter::reportClosedCompositeFailure(const std::string& reason, const char* reasonCode) {
  const bool budgetFailure =
      (reasonCode != nullptr && std::string(reasonCode) == "budget-exceeded") ||
      reason.find("budget") != std::string::npos;
  const char* code = budgetFailure ? "budget-exceeded" : reasonCode;
  if (budgetFailure && _context != nullptr && _context->budget != nullptr &&
      !_context->budget->failed()) {
    _context->budget->reject(reason);
  }
  if (_bakeUnsupported || _rejectUnsupported) {
    addWarning("closed composite bake failed: " + reason +
                   " The static policy rejects the document instead of freezing it.",
               code, SVGDiagnosticAction::Rejected);
    _rejected = true;
    return;
  }
  addWarning("closed composite bake was not produced: " + reason +
                 " The backdrop effect is dropped instead of baking the whole document.",
             code, SVGDiagnosticAction::Dropped);
}

static std::string FormatNativeTrimCloseRatio(int64_t closeAtUs, int64_t durationUs);

static std::string FormatCompositePhase(int64_t phaseUs, int64_t periodUs) {
  if (periodUs <= 0 || phaseUs <= 0) {
    return "0";
  }
  if (phaseUs >= periodUs) {
    return "1";
  }
  return FormatNativeTrimCloseRatio(phaseUs, periodUs);
}

void SVGWriter::writeCompositePatch(SVGBuilder& out, size_t patchIndex,
                                    const std::string& layerPath, const Layer* anchorLayer,
                                    bool fullyConsumed) {
  if (patchIndex >= _compositePatches.size()) {
    return;
  }
  auto& patch = _compositePatches[patchIndex];
  if (patch.emitted) {
    return;
  }
  patch.emitted = true;
  if (patch.region.isEmpty() || patch.frames.empty()) {
    return;
  }
  const tgfx::Layer* targetSpace = nullptr;
  if (_context->sceneFrame != nullptr) {
    const auto* sceneLayer = _context->sceneFrame->LookupLayer(layerPath);
    if (sceneLayer != nullptr && sceneLayer->runtimeLayer != nullptr) {
      targetSpace = sceneLayer->runtimeLayer->parent();
    }
    if (targetSpace == nullptr) {
      targetSpace = _context->sceneFrame->root.get();
    }
  }
  tgfx::Matrix matrix = tgfx::Matrix::I();
  if (patch.coordinateSpace != nullptr && targetSpace != nullptr &&
      patch.coordinateSpace != targetSpace) {
    matrix = patch.coordinateSpace->getRelativeMatrix(targetSpace);
  }
  if (!matrix.isFinite()) {
    addWarning("closed composite patch has a non-finite placement transform.", "backdrop-composite",
               SVGDiagnosticAction::Rejected);
    _rejected = true;
    return;
  }
  const std::string transform = MatrixToSVGTransform(FromTGFX(matrix));
  const bool animatedFrames = patch.dynamic && patch.periodUs > 0 &&
                              !(patch.frames.size() == 1 && patch.frames.front().startUs <= 0 &&
                                patch.frames.front().endUs >= patch.periodUs);
  if (!animatedFrames) {
    const std::string& href = patch.frames.front().href;
    if (href.empty()) {
      return;
    }
    out.openElement("image");
    if (fullyConsumed && !_definitionBody && !_clipPathContent) {
      writeLayerOutputId(out, anchorLayer);
    }
    out.addAttribute("href", href);
    if (!patch.blendStyle.empty()) {
      out.addAttribute("style", patch.blendStyle);
    }
    out.addRequiredAttribute("x", patch.region.left);
    out.addRequiredAttribute("y", patch.region.top);
    out.addRequiredAttribute("width", patch.region.width());
    out.addRequiredAttribute("height", patch.region.height());
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.closeElementSelfClosing();
    return;
  }
  bool hasVisibleFrame = false;
  bool hasTerminalFrame = false;
  for (const auto& frame : patch.frames) {
    if (!frame.href.empty()) {
      hasVisibleFrame = true;
    }
    if (frame.startUs >= patch.periodUs) {
      hasTerminalFrame = true;
    }
  }
  if (!hasVisibleFrame) {
    return;
  }
  bool idAssigned = false;
  for (const auto& frame : patch.frames) {
    if (frame.href.empty()) {
      continue;
    }
    const int64_t startUs = std::clamp(frame.startUs, static_cast<int64_t>(0), patch.periodUs);
    const int64_t endUs = std::clamp(frame.endUs, startUs, patch.periodUs);
    out.openElement("image");
    if (!idAssigned && fullyConsumed && !_definitionBody && !_clipPathContent) {
      writeLayerOutputId(out, anchorLayer);
    }
    idAssigned = true;
    out.addAttribute("href", frame.href);
    if (!patch.blendStyle.empty()) {
      out.addAttribute("style", patch.blendStyle);
    }
    out.addRequiredAttribute("x", patch.region.left);
    out.addRequiredAttribute("y", patch.region.top);
    out.addRequiredAttribute("width", patch.region.width());
    out.addRequiredAttribute("height", patch.region.height());
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addAttribute("visibility", "hidden");
    out.closeElementStart();
    const std::string startKey = FormatCompositePhase(startUs, patch.periodUs);
    const std::string endKey = FormatCompositePhase(endUs, patch.periodUs);
    const bool hasTerminalAfter =
        hasTerminalFrame && startUs < patch.periodUs && endUs >= patch.periodUs;
    out.openElement("animate");
    out.addAttribute("attributeName", "visibility");
    if (startUs <= 0) {
      out.addAttribute("values", "visible;hidden");
      out.addAttribute("keyTimes", "0;" + endKey);
    } else if (endUs >= patch.periodUs) {
      if (hasTerminalAfter) {
        out.addAttribute("values", "hidden;visible;hidden");
        out.addAttribute("keyTimes", "0;" + startKey + ";1");
      } else {
        out.addAttribute("values", "hidden;visible");
        out.addAttribute("keyTimes", "0;" + startKey);
      }
    } else {
      out.addAttribute("values", "hidden;visible;hidden");
      out.addAttribute("keyTimes", "0;" + startKey + ";" + endKey);
    }
    out.addAttribute("calcMode", "discrete");
    out.addAttribute("dur", FormatMicroseconds(patch.periodUs));
    if (patch.repeat) {
      out.addAttribute("repeatCount", "indefinite");
    } else {
      out.addAttribute("fill", "freeze");
    }
    out.closeElementSelfClosing();
    out.closeElement();
  }
}

void SVGWriter::collectCompositeConsumedNodes(const Node* node,
                                              std::unordered_set<const Node*>* nodes) const {
  if (node == nullptr || nodes == nullptr || !nodes->insert(node).second) {
    return;
  }
  switch (node->nodeType()) {
    case NodeType::Layer: {
      const auto* layer = static_cast<const Layer*>(node);
      for (const auto* style : layer->styles) {
        collectCompositeConsumedNodes(style, nodes);
      }
      for (const auto* filter : layer->filters) {
        collectCompositeConsumedNodes(filter, nodes);
      }
      for (const auto* element : layer->contents) {
        collectCompositeConsumedNodes(element, nodes);
      }
      break;
    }
    case NodeType::Group:
    case NodeType::TextBox: {
      for (const auto* element : static_cast<const Group*>(node)->elements) {
        collectCompositeConsumedNodes(element, nodes);
      }
      break;
    }
    case NodeType::Fill:
      collectCompositeConsumedNodes(static_cast<const Fill*>(node)->color, nodes);
      break;
    case NodeType::Stroke:
      collectCompositeConsumedNodes(static_cast<const Stroke*>(node)->color, nodes);
      break;
    case NodeType::ImagePattern:
      collectCompositeConsumedNodes(static_cast<const ImagePattern*>(node)->image, nodes);
      break;
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      for (const auto* stop : static_cast<const Gradient*>(node)->colorStops) {
        collectCompositeConsumedNodes(stop, nodes);
      }
      break;
    }
    case NodeType::Text: {
      for (const auto* run : static_cast<const Text*>(node)->glyphRuns) {
        collectCompositeConsumedNodes(run, nodes);
      }
      break;
    }
    case NodeType::TextModifier: {
      for (const auto* selector : static_cast<const TextModifier*>(node)->selectors) {
        collectCompositeConsumedNodes(selector, nodes);
      }
      break;
    }
    case NodeType::TextPath:
      collectCompositeConsumedNodes(static_cast<const TextPath*>(node)->path, nodes);
      break;
    default:
      break;
  }
}

void SVGWriter::reportUnconsumedDeferredCandidates() {
  if (_context == nullptr || _context->sceneRuntime == nullptr) {
    return;
  }
  const auto* plan = _context->sceneRuntime->animationPlan();
  if (plan == nullptr || !plan->hasDeferredCandidates()) {
    return;
  }
  struct DeferredCandidateOutput {
    std::string instancePath = {};
    std::string nodeId = {};
    int sourceLine = -1;
    int nodeType = 0;
    const std::vector<SVGDiagnostic>* diagnostics = nullptr;

    bool operator<(const DeferredCandidateOutput& other) const {
      if (instancePath != other.instancePath) {
        return instancePath < other.instancePath;
      }
      if (nodeId != other.nodeId) {
        return nodeId < other.nodeId;
      }
      if (sourceLine != other.sourceLine) {
        return sourceLine < other.sourceLine;
      }
      if (nodeType != other.nodeType) {
        return nodeType < other.nodeType;
      }
      const auto& ownMessage = diagnostics == nullptr || diagnostics->empty()
                                   ? std::string()
                                   : diagnostics->front().message;
      const auto& otherMessage = other.diagnostics == nullptr || other.diagnostics->empty()
                                     ? std::string()
                                     : other.diagnostics->front().message;
      return ownMessage < otherMessage;
    }
  };
  std::vector<DeferredCandidateOutput> outputs = {};
  const auto& candidates = plan->InstanceCandidates();
  for (const auto& scope : candidates) {
    auto consumedScope = _compositeConsumedNodes.find(scope.first);
    for (const auto& entry : scope.second) {
      const Node* node = entry.first;
      if (node == nullptr) {
        continue;
      }
      if (consumedScope != _compositeConsumedNodes.end() &&
          consumedScope->second.count(node) != 0) {
        continue;
      }
      const auto* diagnostics = plan->DeferredDiagnosticsFor(scope.first, node);
      if (diagnostics == nullptr || diagnostics->empty()) {
        continue;
      }
      DeferredCandidateOutput output = {};
      output.instancePath = scope.first;
      output.nodeId = node->id;
      output.sourceLine = node->sourceLine;
      output.nodeType = static_cast<int>(node->nodeType());
      output.diagnostics = diagnostics;
      outputs.push_back(std::move(output));
    }
  }
  std::sort(outputs.begin(), outputs.end());
  for (const auto& output : outputs) {
    for (const auto& diagnostic : *output.diagnostics) {
      if (_warnings != nullptr) {
        _warnings->push_back(output.instancePath + ": " + diagnostic.message);
      }
      if (_diagnostics != nullptr) {
        _diagnostics->push_back(diagnostic);
      }
      if (diagnostic.action == SVGDiagnosticAction::Rejected || _animationStrict) {
        _rejected = true;
      }
    }
  }
}

bool SVGWriter::prepareClosedCompositeBakes() {
  if (!_bakeUnsupported || _context == nullptr || _context->sceneRuntime == nullptr ||
      _context->sceneFrame == nullptr || _context->budget == nullptr) {
    return true;
  }
  const auto* animation = _context->sceneRuntime->animationPlan();
  std::vector<SVGDocumentCompositeRequest> requests = {};
  for (const auto& entry : _context->sceneFrame->layers) {
    if (entry.layerPath.empty() || !LayerHasDirectBackdropStyle(entry.source)) {
      continue;
    }
    const bool rendered = DocumentCompositeLayerRendered(entry.runtimeLayer.get());
    if (!rendered) {
      const auto* layerBindings =
          animation == nullptr ? nullptr : animation->BindingsFor(entry.instancePath, entry.source);
      const bool animated =
          layerBindings != nullptr ||
          HasNodeAnimationInScope(_animWriter, animation, entry.instancePath, entry.source);
      if (!animated) {
        continue;
      }
    }
    SVGDocumentCompositeRequest request = {};
    request.layerPath = entry.layerPath;
    request.requiresBackdrop = true;
    requests.push_back(std::move(request));
  }
  if (requests.empty()) {
    return true;
  }
  auto budget = std::make_shared<SVGExportBudget>(DocumentCompositeBudgetLimits(_context->budget));
  SVGDocumentCompositePlan plan = {};
  std::vector<std::string> planWarnings = {};
  if (!BuildSVGDocumentCompositePlan(_context->sceneFrame, requests, animation, _exportOptions,
                                     budget, &plan, &planWarnings)) {
    const std::string reason =
        budget->failed() && !budget->failureReason().empty()
            ? budget->failureReason()
            : (planWarnings.empty() ? budget->failureReason() : planWarnings.front());
    reportClosedCompositeFailure(reason,
                                 budget->failed() ? "budget-exceeded" : "backdrop-composite");
    return false;
  }
  if (budget->failed()) {
    reportClosedCompositeFailure(budget->failureReason(), "budget-exceeded");
    return false;
  }
  for (const auto& consumption : plan.consumptions) {
    const bool unresolvedDynamic = consumption.needsAnimationCompilation &&
                                   (!consumption.discreteDynamic || consumption.samples.empty() ||
                                    consumption.dynamicPeriodUs <= 0);
    if (unresolvedDynamic || consumption.needsExternalAnimationCompilation) {
      reportClosedCompositeFailure(
          "animated content in the closed composite range cannot be baked without freezing "
          "the animation.",
          "animation-rejected");
      return false;
    }
  }
  std::vector<CompositePatch> patches = {};
  std::unordered_map<std::string, CompositeLayerUse> uses = {};
  for (size_t index = 0; index < plan.consumptions.size(); index++) {
    const auto& consumption = plan.consumptions[index];
    const bool dynamic = consumption.discreteDynamic && !consumption.samples.empty();
    const size_t frameCount = dynamic ? consumption.samples.size() : 1;
    CompositePatch patch = {};
    patch.coordinateSpace = plan.scopes[consumption.coordinateScope].runtimeLayer.get();
    patch.periodUs = consumption.dynamicPeriodUs;
    patch.repeat = consumption.dynamicRepeats;
    patch.dynamic = dynamic;
    if (consumption.externalBlend) {
      const auto* closedLayer = plan.scopes[consumption.closedScope].runtimeLayer.get();
      auto blend = closedLayer == nullptr ? BlendMode::Normal : FromTGFX(closedLayer->blendMode());
      const char* blendName = BlendModeToSVGString(blend);
      if (blendName == nullptr) {
        reportClosedCompositeFailure("the closed composite scope uses an unsupported blend mode.");
        return false;
      }
      patch.blendStyle = std::string("mix-blend-mode:") + blendName;
    }
    for (size_t sampleIndex = 0; sampleIndex < frameCount; sampleIndex++) {
      if (sampleIndex > 0 && !budget->consume(SVGBudgetKind::GeneratedElements, 1)) {
        reportClosedCompositeFailure(budget->failureReason(), "budget-exceeded");
        return false;
      }
      auto raster = RenderSVGDocumentComposite(_context->sceneRuntime.get(), &_gpu, plan, index,
                                               _rasterScale, sampleIndex);
      auto state = raster.resource.state;
      if (state != ResourceState::Ready && state != ResourceState::ValidEmpty) {
        const std::string reason = budget->failed() && !budget->failureReason().empty()
                                       ? budget->failureReason()
                                       : (raster.resource.reason.empty()
                                              ? "the closed raster produced no replacement patch."
                                              : raster.resource.reason);
        reportClosedCompositeFailure(reason,
                                     budget->failed() ? "budget-exceeded" : "backdrop-composite");
        return false;
      }
      if (sampleIndex == 0) {
        patch.region = raster.replacementRegion;
      } else if (!(raster.replacementRegion == patch.region)) {
        reportClosedCompositeFailure(
            "a discrete dynamic composite frame changed the replacement region.",
            "backdrop-composite");
        return false;
      }
      CompositePatchFrame frame = {};
      if (dynamic) {
        frame.startUs = consumption.samples[sampleIndex].startUs;
        frame.endUs = consumption.samples[sampleIndex].endUs;
      }
      if (state == ResourceState::Ready && raster.resource.encodedData != nullptr &&
          raster.resource.encodedData->size() > 0) {
        frame.href = "data:image/png;base64," + Base64Encode(raster.resource.encodedData->bytes(),
                                                             raster.resource.encodedData->size());
      }
      patch.frames.push_back(std::move(frame));
    }
    if (patch.frames.empty() && !dynamic) {
      patch.frames.push_back(CompositePatchFrame{});
    }
    patches.push_back(std::move(patch));
    for (size_t scopeIndex = 0; scopeIndex < plan.scopes.size(); scopeIndex++) {
      const auto& scope = plan.scopes[scopeIndex];
      if (scope.frameLayer == std::numeric_limits<size_t>::max() || scope.inputOnly ||
          scope.firstEvent >= consumption.endEvent || scope.firstEvent < consumption.firstEvent) {
        continue;
      }
      CompositeLayerUse use = {};
      use.patch = index;
      use.fullyConsumed = scope.endEvent <= consumption.endEvent;
      uses[scope.layerPath] = use;
    }
  }
  if (!CommitDocumentCompositeBudget(_context->budget, *budget)) {
    reportClosedCompositeFailure(_context->budget->failureReason(), "budget-exceeded");
    return false;
  }
  // Only scopes whose own write is fully replaced and suppressed from the body consume their
  // candidate diagnostics. Masks, sampled backdrop layers and other dependency scopes are not
  // marked; each composition instance is attributed through its own scope instancePath.
  for (const auto& consumption : plan.consumptions) {
    for (size_t scopeIndex = 0; scopeIndex < plan.scopes.size(); scopeIndex++) {
      const auto& scope = plan.scopes[scopeIndex];
      if (scope.source == nullptr || scope.inputOnly ||
          scope.frameLayer == std::numeric_limits<size_t>::max() ||
          scope.firstEvent < consumption.firstEvent || scope.firstEvent >= consumption.endEvent ||
          scope.endEvent > consumption.endEvent) {
        continue;
      }
      collectCompositeConsumedNodes(scope.source, &_compositeConsumedNodes[scope.instancePath]);
    }
  }
  _compositePatches = std::move(patches);
  _compositeLayerUses = std::move(uses);
  addWarning("backdrop-dependent layers were replaced by " +
                 std::to_string(_compositePatches.size()) +
                 " closed composite patch(es); consumed source content is not emitted twice.",
             "backdrop-composite", SVGDiagnosticAction::Approximated);
  for (const auto& patch : _compositePatches) {
    if (patch.dynamic) {
      addWarning("closed composite replacement uses " + std::to_string(patch.frames.size()) +
                     " discrete window(s) over " + FormatMicroseconds(patch.periodUs) +
                     " at a fixed replacement region.",
                 "backdrop-composite", SVGDiagnosticAction::Approximated);
      break;
    }
  }
  return true;
}

//==============================================================================
// SVGWriter – element list and layer writing
//==============================================================================

bool SVGWriter::layerUsesDocumentEmitter(const Layer* layer) const {
  return layer != nullptr;
}

bool SVGWriter::layerEmitsSingleElement(const Layer* layer) const {
  if (layer == nullptr || layer->composition != nullptr || !layer->children.empty()) {
    return false;
  }
  return layerUsesDocumentEmitter(layer) &&
         SVGDocumentEmitter::CanEmitSingleElement(layer->contents);
}

const SVGDocumentSceneLayer* SVGWriter::scopedLayer(const Layer* layer) const {
  if (layer == nullptr || _context->sceneFrame == nullptr) {
    return nullptr;
  }
  const SVGDocumentSceneLayer* found = nullptr;
  for (const auto& candidate : _context->sceneFrame->layers) {
    if (candidate.source != layer || candidate.instancePath != currentScopePath()) {
      continue;
    }
    if (found != nullptr) {
      return nullptr;
    }
    found = &candidate;
  }
  return found;
}

SVGDocumentEmitter& SVGWriter::ensureDocumentEmitter() {
  if (_documentEmitter == nullptr) {
    _documentEmitter = std::make_unique<SVGDocumentEmitter>(
        _defs, static_cast<SVGDocumentEmitterHost*>(this), _doc, _exportOptions, _rejectUnsupported,
        _bakeUnsupported, _context->budget, _budget.maxGeneratedElements, _indentSpaces);
    _documentEmitter->setAnimationWriter(&_animWriter);
    _documentEmitter->setBaseTransform(_foldedBodyMatrix);
    _documentEmitter->setFoldedLayerId(_foldedBodyLayerId);
  }
  return *_documentEmitter;
}

SVGDocumentEmitter& SVGWriter::documentEmitterForScope() {
  auto& emitter = ensureDocumentEmitter();
  emitter.setAnimationWriter(&_animWriter);
  emitter.setInstancePath(currentScopePath());
  emitter.setLayerPath(_currentLayerPath);
  emitter.setClipPathContent(_clipPathContent);
  emitter.setDefinitionBody(_definitionBody);
  emitter.setBaseTransform(_foldedBodyMatrix);
  emitter.setFoldedLayerId(_foldedBodyLayerId);
  return emitter;
}

void SVGWriter::writeDocumentLayerContents(SVGBuilder& out, const Layer* layer, float alpha,
                                           LayerPlacement placement, bool acceptAnyPlacement) {
  if (layer == nullptr) {
    return;
  }
  auto& emitter = documentEmitterForScope();
  _animWriter.SetTransformExtent(layerTransformExtent(layer));
  emitter.writeLayerContents(out, layer, Matrix{}, alpha, placement, acceptAnyPlacement);
  if (emitter.failed() || _animWriter.failed()) {
    _rejected = true;
  }
}

void SVGWriter::beginFoldedBodyTransform(const Matrix& matrix, const std::string& layerId) {
  _foldedBodyMatrix = matrix;
  _foldedBodyLayerId = layerId;
  if (_documentEmitter != nullptr) {
    _documentEmitter->setBaseTransform(matrix);
    _documentEmitter->setFoldedLayerId(layerId);
  }
}

void SVGWriter::endFoldedBodyTransform() {
  _foldedBodyMatrix = Matrix{};
  _foldedBodyLayerId.clear();
  if (_documentEmitter != nullptr) {
    _documentEmitter->setBaseTransform(Matrix{});
    _documentEmitter->setFoldedLayerId({});
  }
}

// The RangeSelector channels that can drive the per-glyph selection factor over time.
static bool CompatibleSampledClock(const SVGAnimationBinding* primary,
                                   const SVGAnimationBinding* binding) {
  if (primary == nullptr || binding == nullptr) {
    return false;
  }
  if (primary == binding) {
    return true;
  }
  const auto* left = primary->animation;
  const auto* right = binding->animation;
  if (left == nullptr || right == nullptr) {
    return false;
  }
  return left->duration == right->duration && left->frameRate == right->frameRate &&
         left->loop == right->loop && primary->offsetUs == binding->offsetUs &&
         primary->playing == binding->playing;
}

// Several source animations can share one SMIL timeline when their periods have a bounded common
// multiple. The sampled tracks then cover that whole period, so every animation keeps its own phase
// without the writer inventing per-animation begin offsets.

bool SVGWriter::hasStructuralFilterAnimation(const Layer* layer) const {
  if (layer == nullptr || _animWriter.plan() == nullptr) {
    return false;
  }
  for (const auto* filter : layer->filters) {
    if (filter == nullptr) {
      continue;
    }
    if ((filter->nodeType() == NodeType::DropShadowFilter ||
         filter->nodeType() == NodeType::InnerShadowFilter) &&
        _animWriter.FindBinding(filter, "shadowOnly") != nullptr) {
      return true;
    }
  }
  for (const auto* style : layer->styles) {
    if (style != nullptr && style->nodeType() == NodeType::DropShadowStyle &&
        _animWriter.FindBinding(style, "showBehindLayer") != nullptr) {
      return true;
    }
  }
  return false;
}

bool SVGWriter::buildFilterVariants(const Layer* layer) {
  _filterVariants.clear();
  _filterVariantSegments.clear();
  if (layer == nullptr) {
    return false;
  }
  std::vector<std::pair<const Node*, const char*>> channels = {};
  const SVGAnimationBinding* primary = nullptr;
  for (const auto* filter : layer->filters) {
    if (filter == nullptr) {
      continue;
    }
    const char* name = nullptr;
    if (filter->nodeType() == NodeType::DropShadowFilter ||
        filter->nodeType() == NodeType::InnerShadowFilter) {
      name = "shadowOnly";
    }
    if (name == nullptr) {
      continue;
    }
    auto* binding = _animWriter.FindBinding(filter, name);
    if (binding == nullptr) {
      continue;
    }
    if (primary != nullptr && !CompatibleSampledClock(primary, binding)) {
      addWarning("shadow structure animation requires a compatible clock.",
                 "shadow-structure-clock", SVGDiagnosticAction::Rejected, layer);
      return false;
    }
    primary = binding;
    channels.emplace_back(filter, name);
  }
  for (const auto* style : layer->styles) {
    if (style == nullptr || style->nodeType() != NodeType::DropShadowStyle) {
      continue;
    }
    auto* binding = _animWriter.FindBinding(style, "showBehindLayer");
    if (binding == nullptr) {
      continue;
    }
    if (primary != nullptr && !CompatibleSampledClock(primary, binding)) {
      addWarning("shadow structure animation requires a compatible clock.",
                 "shadow-structure-clock", SVGDiagnosticAction::Rejected, layer);
      return false;
    }
    primary = binding;
    channels.emplace_back(style, "showBehindLayer");
  }
  if (primary == nullptr || primary->animation->duration <= 0 || channels.empty()) {
    return false;
  }
  double duration = static_cast<double>(primary->animation->duration);
  double frameRate = primary->animation->frameRate > 0 ? primary->animation->frameRate : 60.0;
  std::vector<double> frames = {0.0, duration};
  for (const auto& entry : channels) {
    auto* binding = _animWriter.FindBinding(entry.first, entry.second);
    if (binding == nullptr) {
      continue;
    }
    std::vector<double> channelFrames = {};
    if (SVGTrackCompiler::CollectFrames(binding->channel, duration, &channelFrames)) {
      frames.insert(frames.end(), channelFrames.begin(), channelFrames.end());
    }
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  struct ShadowState {
    std::string key = {};
    std::vector<std::pair<const Node*, bool>> values = {};
  };
  std::vector<ShadowState> states = {};
  for (auto frame : frames) {
    ShadowState state = {};
    for (const auto& entry : channels) {
      auto* binding = _animWriter.FindBinding(entry.first, entry.second);
      if (binding == nullptr) {
        continue;
      }
      auto value = SVGTrackCompiler::Evaluate(binding->channel, frame);
      auto* boolean = std::get_if<bool>(&value);
      bool enabled = boolean != nullptr && *boolean;
      state.key += std::to_string(reinterpret_cast<uintptr_t>(entry.first));
      state.key += ':';
      state.key += entry.second;
      state.key += enabled ? "=1;" : "=0;";
      state.values.emplace_back(entry.first, enabled);
    }
    states.push_back(std::move(state));
  }
  std::vector<FilterVariantSegment> segments = {};
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    if (frames[i] >= frames[i + 1]) {
      continue;
    }
    if (!segments.empty() && states[i].key == _filterVariants[segments.back().variant].state) {
      segments.back().end = frames[i + 1];
      continue;
    }
    size_t variant = _filterVariants.size();
    for (size_t candidate = 0; candidate < _filterVariants.size(); ++candidate) {
      if (_filterVariants[candidate].state == states[i].key) {
        variant = candidate;
        break;
      }
    }
    if (variant == _filterVariants.size()) {
      SVGShadowOverrides overrides = {};
      for (const auto& value : states[i].values) {
        if (value.first->nodeType() == NodeType::DropShadowStyle) {
          overrides.showBehind[value.first] = value.second;
        } else {
          overrides.shadowOnly[value.first] = value.second;
        }
      }
      auto id = writeFilterAndStyleDefs(layer->filters, layer->styles, layer, &overrides);
      if (id.empty()) {
        return false;
      }
      FilterVariant entry = {};
      entry.id = std::move(id);
      entry.state = states[i].key;
      _filterVariants.push_back(std::move(entry));
    }
    FilterVariantSegment segment = {};
    segment.start = frames[i] / duration;
    segment.end = frames[i + 1] / duration;
    segment.variant = variant;
    segments.push_back(segment);
  }
  if (segments.empty() || _filterVariants.empty()) {
    return false;
  }
  _filterVariantSegments = std::move(segments);
  _filterVariantDurationSeconds = duration / frameRate;
  _filterVariantLoop = primary->animation->loop;
  _filterVariantPaused = !primary->playing;
  return true;
}

void SVGWriter::writeFilterStructureAnimates(SVGBuilder& out) {
  if (_filterVariantSegments.size() <= 1 || _filterVariantPaused || _filterVariants.empty()) {
    return;
  }
  // PingPong plays the mirrored sequence, so each switch also fires at the mirrored time and the
  // emitted period doubles. A forward-only list under repeatCount would restart instead of reverse.
  std::vector<std::pair<double, size_t>> points = {};
  for (size_t i = 0; i < _filterVariantSegments.size(); ++i) {
    auto variant = _filterVariantSegments[i].variant;
    if (_filterVariantLoop == LoopMode::PingPong) {
      points.push_back({_filterVariantSegments[i].start * 0.5, variant});
      points.push_back({1.0 - _filterVariantSegments[i].end * 0.5, variant});
    } else {
      points.push_back({_filterVariantSegments[i].start, variant});
    }
  }
  if (_filterVariantLoop == LoopMode::PingPong) {
    std::sort(points.begin(), points.end());
  }
  std::string values;
  std::string keyTimes;
  for (size_t i = 0; i < points.size(); ++i) {
    if (i > 0) {
      values += ';';
      keyTimes += ';';
    }
    values += "url(#" + _filterVariants[points[i].second].id + ")";
    keyTimes += FloatToString(static_cast<float>(points[i].first));
  }
  double durationSeconds = _filterVariantDurationSeconds;
  if (_filterVariantLoop == LoopMode::PingPong) {
    durationSeconds *= 2.0;
  }
  out.openElement("animate");
  out.addAttribute("attributeName", "filter");
  out.addAttribute("values", values);
  out.addAttribute("keyTimes", keyTimes);
  out.addAttribute("calcMode", "discrete");
  out.addAttribute("dur", FloatToString(static_cast<float>(durationSeconds)) + "s");
  if (_filterVariantLoop != LoopMode::Once) {
    out.addAttribute("repeatCount", "indefinite");
  }
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
}

double SVGWriter::layerTransformExtent(const Layer* layer) const {
  tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
  if (layer != nullptr) {
    bounds = ToTGFX(layer->layoutBounds());
    if (bounds.isEmpty()) {
      auto width = layer->width > 0.0f ? layer->width : 0.0f;
      auto height = layer->height > 0.0f ? layer->height : 0.0f;
      bounds = tgfx::Rect::MakeWH(width, height);
    }
  }
  if (bounds.isEmpty()) {
    auto width = _doc == nullptr ? 0.0 : static_cast<double>(_doc->width);
    auto height = _doc == nullptr ? 0.0 : static_cast<double>(_doc->height);
    return std::hypot(width, height);
  }
  auto maxX = std::max(std::fabs(bounds.left), std::fabs(bounds.right));
  auto maxY = std::max(std::fabs(bounds.top), std::fabs(bounds.bottom));
  return std::hypot(maxX, maxY);
}

size_t SVGWriter::writeLayerTransformTracks(SVGBuilder& out, const Layer* layer) {
  _animWriter.SetTransformExtent(layerTransformExtent(layer));
  size_t hostCount = 0;
  _animWriter.WriteLayerTransformHosts(out, layer, &hostCount);
  return hostCount;
}

static bool TextHasDrawableGlyphs(const Text* text) {
  for (const auto* run : text->glyphRuns) {
    if (run->font == nullptr || run->font->unitsPerEm <= 0 || run->glyphs.empty()) {
      continue;
    }
    return true;
  }
  return false;
}

static bool CanBakeTextPaths(const SVGAnimationWriter& writer,
                             const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Text:
        if (!TextHasDrawableGlyphs(static_cast<const Text*>(element))) {
          return false;
        }
        break;
      case NodeType::Group:
        if (!CanBakeTextPaths(writer, static_cast<const Group*>(element)->elements)) {
          return false;
        }
        break;
      case NodeType::TextBox:
        if (!static_cast<const TextBox*>(element)->elements.empty()) {
          return false;
        }
        break;
      case NodeType::TextPath: {
        const auto* textPath = static_cast<const TextPath*>(element);
        if (textPath->path != nullptr && (writer.HasPathPointAnimates(textPath->path) ||
                                          writer.HasBakedShapeAnimates(textPath->path))) {
          return false;
        }
        break;
      }
      default:
        break;
    }
  }
  return true;
}

// Collects the Text nodes under one element list; a Font is only embedded when an actual Text
// glyph run references it, so font definitions nothing uses stay out of the WOFF2 pre-pass.
static void CollectDeepTexts(const std::vector<Element*>& elements,
                             std::vector<const Text*>* texts) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Text) {
      texts->push_back(static_cast<const Text*>(element));
      continue;
    }
    if (element->nodeType() == NodeType::Group) {
      CollectDeepTexts(static_cast<const Group*>(element)->elements, texts);
    } else if (element->nodeType() == NodeType::TextBox) {
      CollectDeepTexts(static_cast<const TextBox*>(element)->elements, texts);
    }
  }
}

static void CollectReachableFonts(const std::vector<Layer*>& roots,
                                  std::unordered_set<const Layer*>* seenLayers,
                                  std::unordered_set<const PAGXDocument*>* seenDocs,
                                  std::vector<Font*>* fonts,
                                  std::vector<const Text*>* collectedTexts) {
  for (auto* layer : roots) {
    if (layer == nullptr || !seenLayers->insert(layer).second) {
      continue;
    }
    std::vector<const Text*> texts = {};
    CollectDeepTexts(layer->contents, &texts);
    for (const auto* text : texts) {
      if (collectedTexts != nullptr) {
        collectedTexts->push_back(text);
      }
      for (const auto* run : text->glyphRuns) {
        if (run != nullptr && run->font != nullptr) {
          fonts->push_back(run->font);
        }
      }
    }
    CollectReachableFonts(layer->children, seenLayers, seenDocs, fonts, collectedTexts);
    if (layer->mask != nullptr) {
      std::vector<Layer*> mask = {layer->mask};
      CollectReachableFonts(mask, seenLayers, seenDocs, fonts, collectedTexts);
    }
    if (layer->composition != nullptr) {
      CollectReachableFonts(layer->composition->layers, seenLayers, seenDocs, fonts,
                            collectedTexts);
    }
    if (layer->externalDoc != nullptr && seenDocs->insert(layer->externalDoc.get()).second) {
      CollectReachableFonts(layer->externalDoc->layers, seenLayers, seenDocs, fonts,
                            collectedTexts);
    }
  }
}

static bool DecodeUnicodeMappingCodePoint(const std::string& text, size_t* index,
                                          uint32_t* codePoint) {
  auto lead = static_cast<unsigned char>(text[*index]);
  if (lead < 0x80) {
    *codePoint = lead;
    *index += 1;
    return true;
  }
  size_t length = 0;
  uint32_t result = 0;
  uint32_t minimum = 0;
  if ((lead & 0xE0) == 0xC0) {
    length = 2;
    result = lead & 0x1F;
    minimum = 0x80;
  } else if ((lead & 0xF0) == 0xE0) {
    length = 3;
    result = lead & 0x0F;
    minimum = 0x800;
  } else if ((lead & 0xF8) == 0xF0) {
    length = 4;
    result = lead & 0x07;
    minimum = 0x10000;
  } else {
    return false;
  }
  if (*index + length > text.size()) {
    return false;
  }
  for (size_t offset = 1; offset < length; ++offset) {
    auto next = static_cast<unsigned char>(text[*index + offset]);
    if ((next & 0xC0) != 0x80) {
      return false;
    }
    result = (result << 6) | (next & 0x3F);
  }
  if (result < minimum || result > 0x10FFFF || (result >= 0xD800 && result <= 0xDFFF)) {
    return false;
  }
  *codePoint = result;
  *index += length;
  return true;
}

static bool IsUnicodeMappedCodePoint(uint32_t codePoint) {
  if (codePoint == 0 || codePoint < 0x20 || codePoint == 0x7F || codePoint > 0x10FFFF ||
      (codePoint >= 0xD800 && codePoint <= 0xDFFF) || (codePoint & 0xFFFFu) >= 0xFFFEu) {
    return false;
  }
  return (codePoint < 0xE000u || codePoint > 0xF8FFu) &&
         (codePoint < 0xF0000u || codePoint > 0xFFFFDu) &&
         (codePoint < 0x100000u || codePoint > 0x10FFFDu);
}

// Builds one consistent Unicode -> glyph map for a Font from every reachable authored Text that
// uses it. Multi-run texts align every GlyphRun in order with the authored codepoints, including
// space-only runs; a shaped run may also omit space glyphs and align with non-space codepoints.
// Any conflicting pair, or a codepoint/glyph the shared format 4/format 12 cmap cannot encode,
// discards the whole map so callers bake glyph outlines instead of emitting placeholder text.
static bool CollectFontUnicodeMapping(const Font* font, const std::vector<const Text*>& texts,
                                      Woff2UnicodeMap* mapping) {
  if (mapping == nullptr) {
    return false;
  }
  mapping->clear();
  if (font == nullptr) {
    return false;
  }
  struct AlignedGlyph {
    const Font* font = nullptr;
    uint16_t glyph = 0;
  };
  std::map<uint32_t, uint16_t> charToGlyph = {};
  std::map<uint16_t, uint32_t> glyphToChar = {};
  std::unordered_set<const Text*> visitedTexts = {};
  bool conflict = false;
  for (const auto* text : texts) {
    if (text == nullptr || !visitedTexts.insert(text).second) {
      continue;
    }
    if (text->text.empty() || text->glyphRuns.empty()) {
      continue;
    }
    std::vector<uint32_t> codePoints = {};
    size_t index = 0;
    bool valid = true;
    while (index < text->text.size()) {
      uint32_t codePoint = 0;
      if (!DecodeUnicodeMappingCodePoint(text->text, &index, &codePoint)) {
        valid = false;
        break;
      }
      codePoints.push_back(codePoint);
    }
    if (!valid || codePoints.empty()) {
      continue;
    }
    std::vector<AlignedGlyph> glyphs = {};
    bool runsValid = true;
    for (const auto* run : text->glyphRuns) {
      if (run == nullptr || run->font == nullptr) {
        runsValid = false;
        break;
      }
      for (auto glyph : run->glyphs) {
        if (glyph == 0 || glyph > run->font->glyphs.size() ||
            run->font->glyphs[glyph - 1] == nullptr) {
          runsValid = false;
          break;
        }
        glyphs.push_back({run->font, glyph});
      }
      if (!runsValid) {
        break;
      }
    }
    if (!runsValid || glyphs.empty()) {
      continue;
    }
    size_t glyphCount = glyphs.size();
    size_t nonSpaceCount = 0;
    for (auto codePoint : codePoints) {
      if (codePoint != ' ') {
        nonSpaceCount++;
      }
    }
    bool exact = glyphCount == codePoints.size();
    bool skipSpaces = !exact && glyphCount == nonSpaceCount && glyphCount < codePoints.size();
    if (!exact && !skipSpaces) {
      continue;
    }
    bool skipText = false;
    std::map<uint32_t, uint16_t> localChar = {};
    std::map<uint16_t, uint32_t> localGlyph = {};
    size_t glyphIndex = 0;
    for (auto codePoint : codePoints) {
      if (!exact && codePoint == ' ') {
        continue;
      }
      if (glyphIndex >= glyphs.size()) {
        skipText = true;
        break;
      }
      const auto& entry = glyphs[glyphIndex++];
      if (!IsUnicodeMappedCodePoint(codePoint) || entry.glyph == 0) {
        skipText = true;
        break;
      }
      if (entry.font != font) {
        continue;
      }
      auto charIt = localChar.find(codePoint);
      if (charIt != localChar.end() && charIt->second != entry.glyph) {
        conflict = true;
        break;
      }
      auto glyphIt = localGlyph.find(entry.glyph);
      if (glyphIt != localGlyph.end() && glyphIt->second != codePoint) {
        conflict = true;
        break;
      }
      localChar[codePoint] = entry.glyph;
      localGlyph[entry.glyph] = codePoint;
    }
    if (conflict) {
      break;
    }
    if (skipText || glyphIndex != glyphs.size()) {
      continue;
    }
    for (const auto& entry : localChar) {
      auto existing = charToGlyph.find(entry.first);
      if (existing != charToGlyph.end() && existing->second != entry.second) {
        conflict = true;
        break;
      }
      auto reverse = glyphToChar.find(entry.second);
      if (reverse != glyphToChar.end() && reverse->second != entry.first) {
        conflict = true;
        break;
      }
      charToGlyph[entry.first] = entry.second;
      glyphToChar[entry.second] = entry.first;
    }
    if (conflict) {
      break;
    }
  }
  if (conflict) {
    return false;
  }
  *mapping = std::move(charToGlyph);
  return !mapping->empty();
}

// Summarizes the real face weight and slant of every reachable Text that runs on `font`. Each axis
// is kept only while all such Texts agree, and faux emphasis is never part of the real face.
static FontFaceDescriptor SummarizeFontFaceDescriptor(const Font* font,
                                                      const std::vector<const Text*>& texts) {
  FontFaceDescriptor descriptor = {};
  if (font == nullptr) {
    return descriptor;
  }
  bool sawText = false;
  for (const auto* text : texts) {
    if (text == nullptr) {
      continue;
    }
    bool usesFont = false;
    for (const auto* run : text->glyphRuns) {
      if (run != nullptr && run->font == font) {
        usesFont = true;
        break;
      }
    }
    if (!usesFont) {
      continue;
    }
    const auto face = ParseCSSFontFaceStyle(text->fontStyle);
    if (!sawText) {
      sawText = true;
      descriptor.hasWeight = true;
      descriptor.weight = face.weight;
      descriptor.hasItalic = true;
      descriptor.italic = face.italic;
      continue;
    }
    if (descriptor.hasWeight && descriptor.weight != face.weight) {
      descriptor.hasWeight = false;
    }
    if (descriptor.hasItalic && descriptor.italic != face.italic) {
      descriptor.hasItalic = false;
    }
  }
  return descriptor;
}

static bool LayerHasEffect(const Layer* layer) {
  return layer != nullptr && (!layer->filters.empty() || !layer->styles.empty());
}

// excludeChildEffects only changes the style input when a descendant layer actually owns an
// effect. Without one, the vector filter chain already consumes the same source.
static bool LayerContentsHaveEffects(const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  for (const auto* child : layer->children) {
    if (LayerHasEffect(child) || LayerContentsHaveEffects(child)) {
      return true;
    }
  }
  if (layer->composition == nullptr) {
    return false;
  }
  for (const auto* compositionLayer : layer->composition->layers) {
    if (LayerHasEffect(compositionLayer) || LayerContentsHaveEffects(compositionLayer)) {
      return true;
    }
  }
  return false;
}

static bool LayerHasExcludeChildEffectsStyle(const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  for (const auto* style : layer->styles) {
    if (style != nullptr && style->excludeChildEffects) {
      return true;
    }
  }
  return false;
}

static bool LayerHasShadowBlendStyle(const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  for (const auto* style : layer->styles) {
    if (style == nullptr) {
      continue;
    }
    if ((style->nodeType() == NodeType::DropShadowStyle ||
         style->nodeType() == NodeType::InnerShadowStyle) &&
        style->blendMode != BlendMode::Normal) {
      return true;
    }
  }
  return false;
}

static bool EffectContourNodeAnimated(const SVGAnimationWriter& writer, const Node* node,
                                      size_t depth) {
  if (node == nullptr) {
    return false;
  }
  if (depth > 64 || writer.BindingsFor(node) != nullptr) {
    return true;
  }
  switch (node->nodeType()) {
    case NodeType::Group:
    case NodeType::TextBox: {
      for (const auto* element : static_cast<const Group*>(node)->elements) {
        if (EffectContourNodeAnimated(writer, element, depth + 1)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Fill:
      return EffectContourNodeAnimated(writer, static_cast<const Fill*>(node)->color, depth + 1);
    case NodeType::Stroke:
      return EffectContourNodeAnimated(writer, static_cast<const Stroke*>(node)->color, depth + 1);
    case NodeType::ImagePattern:
      return EffectContourNodeAnimated(writer, static_cast<const ImagePattern*>(node)->image,
                                       depth + 1);
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      for (const auto* stop : static_cast<const Gradient*>(node)->colorStops) {
        if (EffectContourNodeAnimated(writer, stop, depth + 1)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Text: {
      for (const auto* run : static_cast<const Text*>(node)->glyphRuns) {
        if (EffectContourNodeAnimated(writer, run, depth + 1)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextModifier: {
      for (const auto* selector : static_cast<const TextModifier*>(node)->selectors) {
        if (EffectContourNodeAnimated(writer, selector, depth + 1)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextPath:
      return EffectContourNodeAnimated(writer, static_cast<const TextPath*>(node)->path, depth + 1);
    default:
      return false;
  }
}

static bool EffectContourSubtreeAnimated(const SVGAnimationWriter& writer, const Layer* layer,
                                         size_t depth) {
  if (layer == nullptr) {
    return false;
  }
  if (depth > 64) {
    return true;
  }
  for (const auto* element : layer->contents) {
    if (EffectContourNodeAnimated(writer, element, depth + 1)) {
      return true;
    }
  }
  for (const auto* child : layer->children) {
    if (child == nullptr) {
      continue;
    }
    if (writer.BindingsFor(child) != nullptr ||
        EffectContourSubtreeAnimated(writer, child, depth + 1)) {
      return true;
    }
  }
  return false;
}

static bool LayerEffectNodesAnimated(const SVGAnimationWriter& writer, const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  for (const auto* filter : layer->filters) {
    if (filter != nullptr && writer.BindingsFor(filter) != nullptr) {
      return true;
    }
  }
  for (const auto* style : layer->styles) {
    if (style != nullptr && writer.BindingsFor(style) != nullptr) {
      return true;
    }
  }
  return false;
}

static bool LayerSubtreeSafeForEffectContour(const Layer* layer, size_t depth) {
  if (layer == nullptr) {
    return true;
  }
  if (depth > 64 || layer->composition != nullptr || layer->externalDoc != nullptr ||
      !layer->compositionFilePath.empty() || layer->mask != nullptr || layer->hasScrollRect ||
      layer->clipToBounds || layer->preserve3D || !layer->matrix3D.isIdentity() ||
      layer->rotationX != 0.0f || layer->rotationY != 0.0f || layer->perspective != 0.0f ||
      layer->scaleZ != 1.0f || layer->anchorZ != 0.0f || layer->z != 0.0f ||
      !std::isfinite(layer->alpha) || layer->alpha < 0.0f || (depth > 0 && layer->alpha != 1.0f) ||
      !IsFiniteMatrix(BuildLayerMatrix(layer))) {
    return false;
  }
  for (const auto* filter : layer->filters) {
    if (IsTextureFilterNode(filter)) {
      return false;
    }
  }
  for (const auto* child : layer->children) {
    if (!LayerSubtreeSafeForEffectContour(child, depth + 1)) {
      return false;
    }
  }
  return true;
}

static bool LayerHasBackdropStyle(const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  for (const auto* style : layer->styles) {
    if (style == nullptr) {
      continue;
    }
    if (style->nodeType() == NodeType::BackgroundBlurStyle ||
        style->nodeType() == NodeType::GlassStyle) {
      return true;
    }
  }
  for (const auto* child : layer->children) {
    if (LayerHasBackdropStyle(child)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    for (const auto* compLayer : layer->composition->layers) {
      if (LayerHasBackdropStyle(compLayer)) {
        return true;
      }
    }
  }
  return false;
}

static bool LayerHasDirectBackdropStyle(const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  for (const auto* style : layer->styles) {
    if (style != nullptr && (style->nodeType() == NodeType::BackgroundBlurStyle ||
                             style->nodeType() == NodeType::GlassStyle)) {
      return true;
    }
  }
  return false;
}

bool SVGWriter::isSoftLightInnerShadowLayer(const Layer* layer) const {
  if (layer == nullptr || !layer->children.empty() || layer->composition != nullptr ||
      layer->externalDoc != nullptr || !layer->compositionFilePath.empty() ||
      layer->mask != nullptr || layer->hasScrollRect || layer->clipToBounds || layer->preserve3D ||
      layer->z != 0.0f || !layer->matrix3D.isIdentity() || layer->rotationX != 0.0f ||
      layer->rotationY != 0.0f || layer->perspective != 0.0f || layer->scaleZ != 1.0f ||
      layer->anchorZ != 0.0f || !layer->filters.empty() || layer->styles.empty() ||
      layer->alpha != 1.0f || layer->blendMode != BlendMode::Normal ||
      !layer->passThroughBackground || !layer->antiAlias) {
    return false;
  }
  if (!IsFiniteMatrix(BuildLayerMatrix(layer))) {
    return false;
  }
  if (_animWriter.HasLayerAnimates(layer) || HasNodeAnimation(_animWriter, layer)) {
    return false;
  }
  for (const auto* style : layer->styles) {
    if (style == nullptr || style->nodeType() != NodeType::InnerShadowStyle) {
      return false;
    }
    const auto* bindings = _animWriter.BindingsFor(style);
    if (bindings != nullptr) {
      for (const auto& binding : *bindings) {
        if (binding.channel == nullptr) {
          return false;
        }
        const auto& name = binding.channel->name;
        if (name != "offsetX" && name != "offsetY" && name != "blurX" && name != "blurY" &&
            name != "color") {
          return false;
        }
      }
    }
    const auto* shadow = static_cast<const InnerShadowStyle*>(style);
    if (shadow->blendMode == BlendMode::Normal ||
        BlendModeToFEBlendString(shadow->blendMode) == nullptr || shadow->spread != 0.0f ||
        !std::isfinite(shadow->offsetX) || !std::isfinite(shadow->offsetY) ||
        !std::isfinite(shadow->blurX) || !std::isfinite(shadow->blurY) || shadow->blurX < 0.0f ||
        shadow->blurY < 0.0f || !std::isfinite(shadow->color.red) ||
        !std::isfinite(shadow->color.green) || !std::isfinite(shadow->color.blue) ||
        !std::isfinite(shadow->color.alpha) || shadow->color.colorSpace != ColorSpace::SRGB) {
      return false;
    }
  }
  return HasForegroundPainter(layer->contents) == false && !layer->contents.empty();
}

void SVGWriter::writeSoftLightInnerShadowLayer(SVGBuilder& out, const Layer* layer) {
  std::string sourceId = generateId("softLightSource");
  std::vector<std::string> filterIds = {};
  int shadowIndex = 0;
  for (const auto* style : layer->styles) {
    const auto* shadow = static_cast<const InnerShadowStyle*>(style);
    std::string filterId = generateId("filter");
    _defs->openElement("filter");
    _defs->addAttribute("id", filterId);
    _defs->addAttribute("x", "-50%");
    _defs->addAttribute("y", "-50%");
    _defs->addAttribute("width", "200%");
    _defs->addAttribute("height", "200%");
    _defs->addAttribute("color-interpolation-filters", "sRGB");
    _defs->closeElementStart();
    writeInnerShadowFragment(shadow->blurX, shadow->blurY, shadow->offsetX, shadow->offsetY,
                             shadow->color, shadowIndex++, style, 0.0f, "SourceAlpha");
    _defs->closeElement();
    filterIds.push_back(std::move(filterId));
  }
  openLayerContainer(out, layer);
  writeLayerOutputId(out, layer);
  std::string transform = BuildLayerTransform(layer);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.closeElementStart();
  out.openElement("g");
  out.addAttribute("id", sourceId);
  out.closeElementStart();
  writeDocumentLayerContents(out, layer, 1.0f, LayerPlacement::Background, false);
  out.closeElement();
  for (size_t index = 0; index < layer->styles.size(); ++index) {
    const auto* shadow = static_cast<const InnerShadowStyle*>(layer->styles[index]);
    const char* blendMode = BlendModeToFEBlendString(shadow->blendMode);
    out.openElement("use");
    out.addAttribute("href", "#" + sourceId);
    out.addAttribute("filter", "url(#" + filterIds[index] + ")");
    out.addAttribute("style", std::string("mix-blend-mode:") + blendMode);
    out.closeElementSelfClosing();
  }
  out.closeElement();
}

bool SVGWriter::canPrepareEffectContourInput(const Layer* layer) const {
  if (layer == nullptr || !LayerHasExcludeChildEffectsStyle(layer) ||
      !LayerContentsHaveEffects(layer) || layer->composition != nullptr ||
      layer->externalDoc != nullptr || !layer->compositionFilePath.empty() ||
      LayerHasBackdropStyle(layer) || !LayerSubtreeSafeForEffectContour(layer, 0) ||
      EffectContourSubtreeAnimated(_animWriter, layer, 0) ||
      _animWriter.BindingsFor(layer) != nullptr || hasStructuralFilterAnimation(layer) ||
      std::any_of(layer->filters.begin(), layer->filters.end(), IsTextureFilterNode)) {
    return false;
  }
  Rect bounds = {};
  bool complete = false;
  return ResolveSVGDocumentContourBounds(*layer, &bounds, &complete) && complete;
}

void SVGWriter::writeEffectContourLayer(SVGBuilder& out, SVGDocumentEmitter& emitter,
                                        const Layer* layer, const Matrix& transform,
                                        bool rootLayer) {
  if (layer == nullptr || !layer->visible) {
    return;
  }
  const std::string transformText = MatrixToSVGTransform(transform);
  const bool hasOpacity = !rootLayer && layer->alpha < 1.0f;
  const bool wrapped = !transformText.empty() || hasOpacity;
  if (wrapped) {
    out.openElement("g");
    if (!transformText.empty()) {
      out.addAttribute("transform", transformText);
    }
    if (hasOpacity) {
      out.addAttribute("opacity", CssFloatToString(layer->alpha));
    }
    out.closeElementStart();
  }
  if (!layer->contents.empty()) {
    emitter.setInstancePath(currentScopePath());
    emitter.setLayerPath(_currentLayerPath);
    emitter.setClipPathContent(false);
    emitter.setDefinitionBody(false);
    emitter.setBaseTransform(Matrix{});
    emitter.setFoldedLayerId({});
    emitter.writeLayerContents(out, layer, Matrix{}, 1.0f, LayerPlacement::Background, true);
    if (emitter.failed()) {
      _rejected = true;
    }
  }
  for (const auto* child : layer->children) {
    if (child == nullptr || isMaskOwner(child)) {
      continue;
    }
    writeEffectContourLayer(out, emitter, child, BuildLayerMatrix(child), false);
  }
  if (wrapped) {
    out.closeElement();
  }
}

std::string SVGWriter::prepareEffectContourInput(SVGDocumentEmitter& emitter, const Layer* layer) {
  if (!canPrepareEffectContourInput(layer)) {
    return {};
  }
  Rect bounds = {};
  bool complete = false;
  if (!ResolveSVGDocumentContourBounds(*layer, &bounds, &complete) || !complete) {
    return {};
  }
  const std::string contourId = generateId("effectContour");
  SVGBuilder raw(true, _indentSpaces, 0, 4096, _context->xmlBudget);
  raw.openElement("g");
  raw.addAttribute("id", contourId);
  raw.closeElementStart();
  // Pins the referenced group's bounding box to the contour bounds so feImage maps it 1:1.
  raw.openElement("rect");
  raw.addRequiredAttribute("x", bounds.x);
  raw.addRequiredAttribute("y", bounds.y);
  raw.addRequiredAttribute("width", bounds.width);
  raw.addRequiredAttribute("height", bounds.height);
  raw.addAttribute("fill", "#000000");
  raw.addAttribute("fill-opacity", "0");
  raw.closeElementSelfClosing();
  writeEffectContourLayer(raw, emitter, layer, Matrix{}, true);
  raw.closeElement();
  const bool rawFailed = raw.failed();
  const std::string rawContent = raw.release();
  if (rawFailed || _rejected) {
    _rejected = true;
    return {};
  }
  _defs->addRawContent(rawContent);
  SVGDocumentEffectSourceInputs inputs = {};
  inputs.contentId = "SourceGraphic";
  inputs.contourId = "SourceAlpha";
  inputs.contentWithoutChildEffectsId = contourId;
  inputs.contourWithoutChildEffectsId = contourId;
  inputs.contourWithoutChildEffectsBounds = bounds;
  inputs.viewportImages = true;
  inputs.channelResidual = 0;
  emitter.setEffectSourceInputs(inputs);
  return contourId;
}

bool SVGWriter::layerUsesViewport(const Layer* layer) const {
  if (_definitionBody || !HasExplicitLayerSize(layer)) {
    return false;
  }
  if (LayerOwnChannelNeedsRootClock(_animWriter, layer) ||
      LayerContentHasAnimation(_animWriter, layer)) {
    return false;
  }
  if (layer->composition != nullptr && _context != nullptr && _context->sceneRuntime != nullptr) {
    const auto* plan = _context->sceneRuntime->animationPlan();
    if (plan != nullptr) {
      auto scope =
          _currentLayerPath.empty() ? std::string("root") : _currentLayerPath + "/composition";
      for (const auto* compLayer : layer->composition->layers) {
        if (HasNodeAnimationInScope(_animWriter, plan, scope, compLayer)) {
          return false;
        }
      }
    }
  }
  return true;
}

bool SVGWriter::layerNeedsContainer(const Layer* layer, bool scrollRectClip, bool hasScrollOffset,
                                    bool animated) const {
  if (layer == nullptr) {
    return false;
  }
  // A layer with no own content and one child is a pass-through wrapper: the child carries its own
  // identity and structure, so the wrapper element and its id are elided.
  const bool singleChildWrapper = layer->contents.empty() && layer->children.size() == 1;
  return !BuildLayerMatrix(layer).isIdentity() || !std::isfinite(layer->alpha) ||
         layer->alpha < 1.0f || !layer->filters.empty() || !layer->styles.empty() ||
         hasValidMask(layer) || layer->blendMode != BlendMode::Normal || scrollRectClip ||
         hasScrollOffset || animated || !layer->antiAlias || !layer->passThroughBackground ||
         layer->composition != nullptr || layerUsesViewport(layer) ||
         (!layer->id.empty() && HasNodeAnimation(_animWriter, layer)) ||
         (!layer->id.empty() && !layerEmitsSingleElement(layer) && !singleChildWrapper);
}

bool SVGWriter::layerCanFoldTransform(const Layer* layer, bool scrollRectClip, bool hasScrollOffset,
                                      bool hasMask) const {
  if (layer == nullptr || hasMask || scrollRectClip || hasScrollOffset ||
      layerUsesViewport(layer) || !std::isfinite(layer->alpha) || layer->alpha < 1.0f ||
      !layer->filters.empty() || !layer->styles.empty() || layer->blendMode != BlendMode::Normal ||
      !layer->antiAlias || !layer->passThroughBackground || !layer->children.empty() ||
      layer->composition != nullptr) {
    return false;
  }
  return !LayerBodyIsAnimated(_animWriter, layer);
}

void SVGWriter::openLayerContainer(SVGBuilder& out, const Layer* layer) {
  const bool viewport = layerUsesViewport(layer);
  out.openElement(viewport ? "svg" : "g");
  if (!viewport) {
    return;
  }
  if (HasExplicitLayerDimension(layer->width)) {
    out.addRequiredAttribute("width", layer->width);
  }
  if (HasExplicitLayerDimension(layer->height)) {
    out.addRequiredAttribute("height", layer->height);
  }
  // PAGX layer dimensions are layout bounds, not a clip, so the viewport must not crop content.
  out.addAttribute("overflow", "visible");
}

void SVGWriter::writeLayer(SVGBuilder& out, const Layer* layer, const std::string& layerPath) {
  if (layer == nullptr) {
    return;
  }
  // A mask target is emitted into <defs>, never as ordinary content.
  if (isMaskOwner(layer)) {
    return;
  }
  std::string resolvedPath = layerPath;
  const SVGDocumentSceneLayer* layerInstance = nullptr;
  if (_context->sceneFrame != nullptr) {
    layerInstance = resolvedPath.empty()
                        ? _context->sceneFrame->LookupLayer(currentScopePath(), layer)
                        : _context->sceneFrame->LookupLayer(resolvedPath);
    if (layerInstance == nullptr) {
      layerInstance = scopedLayer(layer);
    }
    if (resolvedPath.empty() && layerInstance != nullptr) {
      resolvedPath = layerInstance->layerPath;
    }
  }
  SVGLayerPathScope activePath(&_currentLayerPath, resolvedPath);
  SVGDocumentLayerContext layerContext = {};
  layerContext.source = layer;
  layerContext.instancePath = currentScopePath();
  layerContext.layerPath = resolvedPath;
  layerContext.isBindingTarget = layerInstance == nullptr || layerInstance->isBindingTarget;
  _animWriter.SetLayerContext(&layerContext);
  bool compositePartial = false;
  if (!resolvedPath.empty() && !_definitionBody && !_clipPathContent) {
    auto use = _compositeLayerUses.find(resolvedPath);
    if (use != _compositeLayerUses.end() && use->second.patch < _compositePatches.size()) {
      const auto& entry = use->second;
      if (!_compositePatches[entry.patch].emitted) {
        writeCompositePatch(out, entry.patch, resolvedPath, layer, entry.fullyConsumed);
        if (_rejected) {
          return;
        }
      }
      if (entry.fullyConsumed) {
        return;
      }
      compositePartial = true;
    }
  }
  // An animated visibility channel turns the layer into a lasting SMIL host, so the static invisible
  // state must not elide the element that carries the animation. A hidden layer is skipped
  // regardless of whether it owns a mask: the mask only describes what the owner clips, it does not
  // make hidden content visible.
  bool animated = _animWriter.HasLayerAnimates(layer);
  bool subtreeAnimated =
      animated || HasNodeAnimation(_animWriter, layer) ||
      HasNestedCompositionAnimation(_animWriter, _animWriter.plan(), resolvedPath, layer);
  if (!layer->visible && !animated) {
    return;
  }
  const bool excludeChildEffectsInputs =
      LayerHasExcludeChildEffectsStyle(layer) && LayerContentsHaveEffects(layer);
  _filterVariants.clear();
  _filterVariantSegments.clear();
  if (!excludeChildEffectsInputs && !LayerHasShadowBlendStyle(layer) &&
      hasStructuralFilterAnimation(layer) && !buildFilterVariants(layer)) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has an animated shadow structure that cannot be represented.",
               "shadow-structure", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return;
  }

  if (_bakeUnsupported && !_definitionBody && !_clipPathContent && !compositePartial &&
      LayerHasDirectBackdropStyle(layer)) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has a backdrop-dependent style without a closed composite replacement.",
               "backdrop-composite", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return;
  }

  // Probe for features SVG cannot losslessly represent (TextPath, TextModifier,
  // diamond/conic gradient, an x/y-varying perspective, shared 3D depth). If any trip AND
  // rasterization is enabled, bake the whole layer to a
  // PNG so the visual result is preserved. The alternative (silently dropping unsupported
  // elements / degrading gradients to radial) is what the vector path below does.
  // The probe covers layer contents and TextureFilter chains that combine with styles or filters
  // requiring rasterization. Standalone layer styles, including BackgroundBlurStyle and GlassStyle,
  // remain handled separately by the explicit skip in writeStyleList / writeFilterAndStyleDefs.
  auto features = compositePartial ? SVGFeatureFlags{} : ProbeLayerFeaturesForSVG(layer);
  // TextModifier is resolvable when every target Text carries full GlyphRun channels: the resolver
  // bakes the per-character transform into the glyphs, so the layer can stay vector.
  if (features.hasTextModifier && _resolver.CanBakeTextModifiers(layer->contents)) {
    features.hasTextModifier = false;
  }
  // TextPath is resolvable for layers whose text already carries drawable glyph data: the exporter
  // computes the final glyph matrices with the same tgfx algorithm.
  if (features.hasTextPath && CanBakeTextPaths(_animWriter, layer->contents)) {
    features.hasTextPath = false;
  }
  // excludeChildEffects selects a style input that excludes the children's own effects. When the
  // child subtree can be mirrored as an independent vector contour, the style reads that raw input
  // while the real child composite is emitted once; otherwise the layer keeps the closed raster
  // fallback under PreserveAppearance instead of misreading SourceAlpha with child effects.
  const bool contourInputCapable =
      !compositePartial && excludeChildEffectsInputs && canPrepareEffectContourInput(layer);
  bool exactStyleBake = !compositePartial && LayerHasExcludeChildEffectsStyle(layer) &&
                        (LayerHasBackdropStyle(layer) || LayerContentsHaveEffects(layer)) &&
                        !contourInputCapable;
  if (exactStyleBake) {
    if (_rejectUnsupported || animated || LayerEffectNodesAnimated(_animWriter, layer)) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' uses excludeChildEffects and cannot be represented as vector or frozen.",
                 "style-exclude-child-effects", SVGDiagnosticAction::Rejected);
      _rejected = true;
      return;
    }
    if (_bakeUnsupported) {
      if (subtreeAnimated || LayerEffectNodesAnimated(_animWriter, layer)) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' is animated and uses excludeChildEffects; PreserveAppearance cannot "
                       "bake without freezing the animation.",
                   "style-exclude-child-effects", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      auto result = rasterizeLayerAsImage(out, layer);
      if (result == RasterizeResult::Failed) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' failed the excludeChildEffects bake and PreserveAppearance cannot "
                       "fall back to vector output.",
                   "style-exclude-child-effects", SVGDiagnosticAction::Rejected);
        _rejected = true;
        return;
      }
      return;
    }
  }
  // VectorOnly rejects content that cannot be expressed without a new effect bitmap instead of
  // silently degrading it.
  if (features.needsRasterization() && _rejectUnsupported) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' uses SVG-unsupported features and was rejected by staticPolicy VectorOnly.",
               "unsupported-feature", SVGDiagnosticAction::Rejected);
    _rejected = true;
    return;
  }
  // Rasterizing an animated layer would freeze it into a single frame. PreserveAppearance must fail
  // instead of silently dropping a static feature the renderer still consumes; only BestEffort keeps
  // the degraded vector output.
  if (features.needsRasterization()) {
    if (subtreeAnimated) {
      if (_bakeUnsupported) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' is animated and uses SVG-unsupported features (TextPath / "
                       "TextModifier / diamond or conic gradient / non-affine perspective / "
                       "TextureFilter combined with layer styles, InnerShadowFilter, or "
                       "NoiseFilter); PreserveAppearance cannot bake without freezing the "
                       "animation.",
                   "unsupported-feature", SVGDiagnosticAction::Rejected);
        _rejected = true;
        return;
      }
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' is animated and uses SVG-unsupported features (TextPath / "
                     "TextModifier / diamond or conic gradient / non-affine perspective / "
                     "TextureFilter combined with layer styles, InnerShadowFilter, or "
                     "NoiseFilter); the layer is kept as best-effort vector with those features "
                     "dropped or downgraded.",
                 "unsupported-feature", SVGDiagnosticAction::Approximated);
    } else if (_bakeUnsupported) {
      auto result = rasterizeLayerAsImage(out, layer);
      if (result == RasterizeResult::Baked || result == RasterizeResult::ValidEmpty) {
        return;
      }
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' uses SVG-unsupported features and its required bake failed; "
                     "PreserveAppearance cannot emit a lossy vector fallback.",
                 "unsupported-feature", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return;
    } else {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' uses SVG-unsupported features (TextPath / TextModifier / diamond or "
                     "conic gradient / non-affine perspective / TextureFilter combined with layer "
                     "styles, InnerShadowFilter, or NoiseFilter) and the static policy keeps "
                     "vector output; emitting as best-effort vector with those features dropped "
                     "or downgraded to radial.",
                 "unsupported-feature", SVGDiagnosticAction::Approximated);
    }
  }

  // BestEffort keeps authored vector output; unsupported content is diagnosed by the emitter.
  if (isSoftLightInnerShadowLayer(layer)) {
    writeSoftLightInnerShadowLayer(out, layer);
    return;
  }

  // A shadow style composited with a non-normal blend mode cannot be expressed inside one filter
  // graph: SVG has no primitive-level blend mode. Only the strictly recognised soft-light inner
  // shadow structure above is emitted as independent filtered layers; every other shape is
  // rejected or baked by PreserveAppearance and dropped explicitly by BestEffort instead of being
  // flattened into a normal feMerge.
  const bool shadowBlendUnhandled = !compositePartial && LayerHasShadowBlendStyle(layer);
  if (shadowBlendUnhandled) {
    const std::string blendLayerName = layer->id.empty() ? std::string("(unnamed)") : layer->id;
    if (_rejectUnsupported) {
      addWarning("layer '" + blendLayerName +
                     "' uses a shadow style blend mode that is not a recognised soft-light inner "
                     "shadow structure.",
                 "style-blend-mode", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return;
    }
    if (_bakeUnsupported) {
      if (subtreeAnimated || LayerEffectNodesAnimated(_animWriter, layer)) {
        addWarning("layer '" + blendLayerName +
                       "' animates a shadow style blend mode that cannot be represented as "
                       "independent vector layers; PreserveAppearance cannot bake without "
                       "freezing the animation.",
                   "style-blend-mode", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      auto result = rasterizeLayerAsImage(out, layer);
      if (result == RasterizeResult::Failed) {
        addWarning(
            "layer '" + blendLayerName + "' failed its closed bake for a shadow style blend mode.",
            "style-blend-mode", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
      }
      return;
    }
    addWarning("layer '" + blendLayerName +
                   "' shadow styles with a non-normal blend mode cannot be separated into "
                   "independent SVG layers; the styles are dropped and the layer content is kept.",
               "style-blend-mode", SVGDiagnosticAction::Dropped, layer);
  }

  const bool scrollRectClip = scrollRectNeedsClip(layer);
  const bool hasScrollOffset =
      layer->hasScrollRect && (layer->scrollRect.x != 0.0f || layer->scrollRect.y != 0.0f);
  const bool hasMask = hasValidMask(layer);

  const Matrix layerMatrix = BuildLayerMatrix(layer);
  const bool matrixIdentity = layerMatrix.isIdentity();
  bool needsContainer = layerNeedsContainer(layer, scrollRectClip, hasScrollOffset, animated);

  // PAGX geometry carries no matrix, so shapes are commonly wrapped in a transform-only Layer.
  // SVG can put that matrix on the emitted elements, so a static layer that needs a container only
  // for its own transform folds it into its draws. A layer id moves onto the element the same way
  // when the body is provably one element; sized layers keep their nested <svg> viewport.
  const bool singleElementBody = !layer->id.empty() && layerEmitsSingleElement(layer);
  const bool foldLayerTransform =
      needsContainer && layerCanFoldTransform(layer, scrollRectClip, hasScrollOffset, hasMask) &&
      (layer->id.empty() || singleElementBody) && (!matrixIdentity || singleElementBody);
  if (foldLayerTransform) {
    needsContainer = false;
  }

  // Only an animated alpha forces the group form; a transform-only animation must keep the static
  // per-child distribution so overlapping children keep compositing exactly as before. A layer that
  // needs an offscreen composite (filter, style, blend, pixel mask) must also fold alpha onto the
  // group: distributing it per child would apply the effect before the group alpha instead of after.
  bool alphaAnimated = _animWriter.HasAlphaAnimation(layer);
  // The source decides group vs per-draw alpha from its real offscreen requirement; an animation or
  // style alone must not switch the layer to <g opacity>.
  bool groupAlphaRequired = layer->groupOpacity || needsLayerIsolation(layer);
  bool useGroupAlpha = groupAlphaRequired || (alphaAnimated && LayerPaintsAtMostOnce(layer));
  if (alphaAnimated && !useGroupAlpha) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' animates alpha on a multi-draw pass-through layer; per-draw alpha "
                   "compilation is required and is not available.",
               "layer-alpha-per-draw", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return;
  }
  float perChildAlpha = (!useGroupAlpha && layer->alpha < 1.0f) ? layer->alpha : 1.0f;

  if (!needsContainer) {
    if (foldLayerTransform || singleElementBody) {
      beginFoldedBodyTransform(foldLayerTransform ? layerMatrix : Matrix{},
                               _context->layerOutputId(layer->id));
      writeLayerBody(out, layer, layerPath, perChildAlpha, compositePartial);
      endFoldedBodyTransform();
      return;
    }
    writeLayerBody(out, layer, layerPath, perChildAlpha, compositePartial);
    return;
  }

  bool hasContent =
      !layer->contents.empty() || !layer->children.empty() || layer->composition != nullptr;

  // PAGX/tgfx mask semantics: the mask is evaluated in the layer owner's
  // *parent* coordinate space (Layer::getMaskData uses
  // mask->getRelativeMatrix3D(owner), which excludes owner's own matrix). SVG
  // resolves `mask` / `clip-path` (with userSpaceOnUse) in the *referencing
  // element's* user coordinate system, so the layer's own transform must NOT
  // sit on the same element as the mask attribute — otherwise the mask gets
  // dragged along with `left`/`top` and any rotation/scale on the layer,
  // visibly drifting away from where the renderer places it.
  //
  // Solution: when the layer has a mask (alpha/luminance/contour), split into
  // an outer container (mask + opacity + blend, NO transform/filter) and an inner
  // <g> (transform + filter + scrollRect clip). Keeping the filter on the
  // transformed group preserves layer-local units for userSpaceOnUse filter
  // regions even when the mask lives in the parent coordinate space. For layers
  // without a mask, both sets collapse onto a single container.
  bool transformAnimated = _animWriter.HasTransformAnimation(layer);
  bool hostedTransform = false;
  std::string deferredScrollClipId = {};
  if (transformAnimated) {
    _animWriter.SetTransformExtent(layerTransformExtent(layer));
    _animWriter.PrepareLayerTransform(layer, &hostedTransform);
  }

  std::string filterId;
  if (!shadowBlendUnhandled && !_filterVariants.empty()) {
    filterId = _filterVariants.front().id;
  } else if (shadowBlendUnhandled) {
    if (!layer->filters.empty()) {
      filterId = writeFilterAndStyleDefs(layer->filters, {}, layer);
    }
  } else if (!layer->filters.empty() || !layer->styles.empty()) {
    const bool hasTextureFilter =
        std::any_of(layer->filters.begin(), layer->filters.end(), IsTextureFilterNode);
    bool hasBlurFilter = false;
    bool hasShadowOnlyShadowFilter = false;
    if (!hasTextureFilter) {
      for (const auto* filter : layer->filters) {
        if (filter == nullptr) {
          continue;
        }
        if (filter->nodeType() == NodeType::BlurFilter) {
          hasBlurFilter = true;
        } else if (filter->nodeType() == NodeType::DropShadowFilter) {
          hasShadowOnlyShadowFilter =
              hasShadowOnlyShadowFilter || static_cast<const DropShadowFilter*>(filter)->shadowOnly;
        } else if (filter->nodeType() == NodeType::InnerShadowFilter) {
          hasShadowOnlyShadowFilter = hasShadowOnlyShadowFilter ||
                                      static_cast<const InnerShadowFilter*>(filter)->shadowOnly;
        }
      }
    }
    const bool useLegacyBlurShadow = hasBlurFilter && hasShadowOnlyShadowFilter;
    // TextureFilter and Blur plus shadowOnly shadow chains use the legacy aggregated emitter.
    const bool useLegacyAggregated = hasTextureFilter || useLegacyBlurShadow;
    if (useLegacyAggregated) {
      filterId = writeFilterAndStyleDefs(layer->filters, layer->styles, layer);
    } else {
      auto& emitter = documentEmitterForScope();
      const std::string layerName = layer->id.empty() ? std::string("(unnamed)") : layer->id;
      std::string contourId = {};
      if (contourInputCapable) {
        contourId = prepareEffectContourInput(emitter, layer);
      }
      const bool unresolvedContour =
          excludeChildEffectsInputs && (!contourInputCapable || contourId.empty());
      if (unresolvedContour) {
        emitter.setEffectSourceInputs(SVGDocumentEffectSourceInputs{});
        if (_rejectUnsupported || _bakeUnsupported) {
          addWarning("layer '" + layerName +
                         "' uses excludeChildEffects with child effects that cannot be "
                         "separated into an independent vector contour input.",
                     "style-exclude-child-effects", SVGDiagnosticAction::Rejected, layer);
          _rejected = true;
          return;
        }
        addWarning("layer '" + layerName +
                       "' uses excludeChildEffects with child effects that cannot be separated "
                       "into an independent vector contour input; the style is dropped and the "
                       "composited child content is kept.",
                   "style-exclude-child-effects", SVGDiagnosticAction::Dropped, layer);
        if (!layer->filters.empty()) {
          filterId = writeFilterAndStyleDefs(layer->filters, {}, layer);
        }
      } else {
        filterId = emitter.writeLayerEffectDefs(layer, false);
        emitter.setEffectSourceInputs(SVGDocumentEffectSourceInputs{});
        if (emitter.failed()) {
          _rejected = true;
        }
      }
    }
  }

  openLayerContainer(out, layer);
  if (hasMask) {
    writeLayerOuterAttributes(out, layer);
  } else {
    writeLayerGroupAttributes(out, layer, filterId, scrollRectClip, hostedTransform,
                              &deferredScrollClipId);
  }

  if (!hasContent) {
    if (animated) {
      out.closeElementStart();
      _animWriter.WriteLayerOuterAnimates(out, layer);
      size_t transformHosts = writeLayerTransformTracks(out, layer);
      for (size_t i = 0; i < transformHosts; ++i) {
        out.closeElement();
      }
      out.closeElement();
      return;
    }
    out.closeElementSelfClosing();
    return;
  }

  // Inner <g> carrying the layer's own transform + filter + scrollRect clip. Only
  // emitted when the outer container took the mask attribute; otherwise everything
  // already lives on the outer container.
  bool needsInnerWrapper = hasMask && (!BuildLayerTransform(layer).empty() || scrollRectClip ||
                                       transformAnimated || !filterId.empty());
  size_t transformHosts = 0;

  out.closeElementStart();
  if (!needsInnerWrapper) {
    writeFilterStructureAnimates(out);
  }

  if (animated) {
    _animWriter.WriteLayerOuterAnimates(out, layer);
  }

  if (needsInnerWrapper) {
    out.openElement("g");
    writeLayerInnerAttributes(out, layer, filterId, scrollRectClip, hostedTransform,
                              &deferredScrollClipId);
    out.closeElementStart();
    writeFilterStructureAnimates(out);
    if (transformAnimated) {
      transformHosts = writeLayerTransformTracks(out, layer);
    }
  } else if (transformAnimated) {
    transformHosts = writeLayerTransformTracks(out, layer);
  }

  bool scrollClipWrapper = !deferredScrollClipId.empty();
  if (scrollClipWrapper) {
    out.openElement("g");
    out.addAttribute("clip-path", "url(#" + deferredScrollClipId + ")");
    out.closeElementStart();
  }

  // When scrollRect is active, wrap all content in an inner <g> that shifts
  // the content by (-scrollRect.x, -scrollRect.y) so that the scroll origin
  // aligns with the viewport's (0,0).
  if (hasScrollOffset) {
    out.openElement("g");
    out.addAttribute("transform", "translate(" + FloatToString(-layer->scrollRect.x) + "," +
                                      FloatToString(-layer->scrollRect.y) + ")");
    out.closeElementStart();
  }

  writeLayerBody(out, layer, layerPath, perChildAlpha, compositePartial);

  if (hasScrollOffset) {
    out.closeElement();
  }

  if (scrollClipWrapper) {
    out.closeElement();
  }

  for (size_t i = 0; i < transformHosts; ++i) {
    out.closeElement();
  }

  if (needsInnerWrapper) {
    out.closeElement();
  }

  out.closeElement();
}

void SVGWriter::writeLayerBody(SVGBuilder& out, const Layer* layer, const std::string& layerPath,
                               float perChildAlpha, bool suppressOwnBackground) {
  bool hasComposition = layer->composition != nullptr;
  bool hasForeground = !hasComposition && HasForegroundPainter(layer->contents);
  bool documentContents = !hasComposition;
  if (!hasComposition && !suppressOwnBackground) {
    writeDocumentLayerContents(out, layer, perChildAlpha, LayerPlacement::Background, false);
    if (_rejected) {
      return;
    }
  }
  if (hasComposition) {
    std::string scopePath = layerPath.empty() ? std::string() : layerPath + "/composition";
    bool hasScope = !scopePath.empty();
    if (hasScope) {
      BeginLayerInstance(scopePath);
    }
    const auto& compositionLayers = layer->composition->layers;
    for (size_t index = 0; index < compositionLayers.size(); index++) {
      const auto* compLayer = compositionLayers[index];
      std::string compPath =
          scopePath.empty() ? std::string() : scopePath + "/layer[" + std::to_string(index) + "]";
      if (perChildAlpha < 1.0f) {
        out.openElement("g");
        out.addAttribute("opacity", CssFloatToString(perChildAlpha));
        out.closeElementStart();
        writeLayer(out, compLayer, compPath);
        out.closeElement();
      } else {
        writeLayer(out, compLayer, compPath);
      }
    }
    if (hasScope) {
      EndLayerInstance();
    }
  }
  for (size_t index = 0; index < layer->children.size(); index++) {
    const auto* child = layer->children[index];
    if (isMaskOwner(child)) {
      continue;
    }
    std::string childPath =
        layerPath.empty() ? std::string() : layerPath + "/layer[" + std::to_string(index) + "]";
    if (perChildAlpha < 1.0f) {
      out.openElement("g");
      out.addAttribute("opacity", CssFloatToString(perChildAlpha));
      out.closeElementStart();
      writeLayer(out, child, childPath);
      out.closeElement();
    } else {
      writeLayer(out, child, childPath);
    }
  }
  if (hasForeground && documentContents) {
    writeDocumentLayerContents(out, layer, perChildAlpha, LayerPlacement::Foreground, false);
    if (_rejected) {
      return;
    }
  }
}

void SVGWriter::writeLayerOuterAttributes(SVGBuilder& out, const Layer* layer) {
  writeLayerOutputId(out, layer);

  if (layer->alpha < 1.0f && (layer->groupOpacity || needsLayerIsolation(layer))) {
    out.addAttribute("opacity", CssFloatToString(layer->alpha));
  } else if (_animWriter.HasAlphaAnimation(layer)) {
    // Animated alpha always takes the group form, so the static value becomes the SMIL baseline.
    out.addAttribute("opacity", CssFloatToString(layer->alpha));
  }

  if (!layer->visible && _animWriter.plan() != nullptr &&
      _animWriter.HasVisibilityAnimation(layer)) {
    // Only reachable when writeLayer kept the layer because it drives a visibility animation.
    out.addAttribute("visibility", "hidden");
  }

  if (!layer->antiAlias) {
    // SVG has no per-shape anti-aliasing switch, but crispEdges turns off the coverage smoothing
    // that antiAlias=false disables in the renderer.
    out.addAttribute("shape-rendering", "crispEdges");
  }

  bool blendAnimated = _animWriter.FindBinding(layer, "blendMode") != nullptr;
  if (layer->blendMode != BlendMode::Normal || blendAnimated) {
    auto blendStr = BlendModeToSVGString(layer->blendMode);
    if (blendStr) {
      out.addAttribute("style", std::string("mix-blend-mode:") + blendStr);
    }
  }

  if (hasValidMask(layer)) {
    if (layer->maskType == MaskType::Contour && !ContourMaskNeedsAlpha(layer->mask)) {
      // Contour masking uses <clipPath> which only supports geometry clipping.
      auto clipId = writeClipPathDef(layer->mask, layer);
      if (!clipId.empty()) {
        out.addAttribute("clip-path", "url(#" + clipId + ")");
      }
    } else {
      // Alpha and Luminance masking use <mask> which supports the alpha channel. A contour mask
      // with any stroke also needs it, because its ring lies outside the fill area.
      auto maskType = layer->maskType == MaskType::Contour ? MaskType::Alpha : layer->maskType;
      auto maskId = writeMaskDef(layer->mask, layer, maskType);
      if (!maskId.empty()) {
        out.addAttribute("mask", "url(#" + maskId + ")");
      }
    }
  }
}

void SVGWriter::writeLayerOutputId(SVGBuilder& out, const Layer* layer) {
  if (_context == nullptr || layer == nullptr) {
    return;
  }
  const std::string id = _context->layerOutputId(layer->id);
  if (!id.empty()) {
    out.addAttribute("id", id);
  }
}

void SVGWriter::writeLayerInnerAttributes(SVGBuilder& out, const Layer* layer,
                                          const std::string& filterId, bool scrollRectClip,
                                          bool hostedTransform, std::string* deferredScrollClipId) {
  // An animated transform is emitted as additive <animateTransform> children, so the static
  // attribute becomes the frame-0 baseline that applies before the timeline starts.
  bool transformAnimated = _animWriter.HasTransformAnimation(layer);
  if (!hostedTransform) {
    std::string transform = transformAnimated
                                ? MatrixToSVGTransform(_animWriter.LayerTransformBaseMatrix(layer))
                                : BuildLayerTransform(layer);
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
  }
  if (!filterId.empty()) {
    out.addAttribute("filter", "url(#" + filterId + ")");
  }

  // scrollRect clips the layer's content to a viewport rectangle and offsets
  // the content by the scroll origin. SVG natively supports <clipPath> so we
  // emit a vector clip rooted in the layer's own (post-transform) coordinate
  // space — same as the renderer, where ClipScrollRect runs after concat'ing
  // the layer matrix. Layers without a scrollRect need no clip.
  if (scrollRectClip) {
    auto scrollClipId = writeScrollRectClipDef(layer);
    if (hostedTransform && deferredScrollClipId != nullptr) {
      *deferredScrollClipId = scrollClipId;
    } else {
      out.addAttribute("clip-path", "url(#" + scrollClipId + ")");
    }
  }
}

void SVGWriter::writeLayerGroupAttributes(SVGBuilder& out, const Layer* layer,
                                          const std::string& filterId, bool scrollRectClip,
                                          bool hostedTransform, std::string* deferredScrollClipId) {
  // No mask path: outer and inner attributes collapse onto the same container. The
  // contour-clip and scrollRect both want `clip-path`, but a no-mask layer
  // never produces a contour clip, so there's no collision here.
  writeLayerOuterAttributes(out, layer);
  writeLayerInnerAttributes(out, layer, filterId, scrollRectClip, hostedTransform,
                            deferredScrollClipId);
}

std::string SVGWriter::writeScrollRectClipDef(const Layer* layer) {
  auto& sr = layer->scrollRect;
  std::string scrollClipId = generateId("scrollClip");
  _defs->openElement("clipPath");
  _defs->addAttribute("id", scrollClipId);
  _defs->closeElementStart();
  _defs->openElement("rect");
  _defs->addRequiredAttribute("width", sr.width);
  _defs->addRequiredAttribute("height", sr.height);
  _defs->closeElementSelfClosing();
  _defs->closeElement();
  return scrollClipId;
}

//==============================================================================
// Main Export function
//==============================================================================

static SVGBudget ResolveBudget(const SVGBudget& budget) {
  const SVGBudget defaults = {};
  SVGBudget resolved = budget;
  if (resolved.maxReferenceDepth == 0) {
    resolved.maxReferenceDepth = defaults.maxReferenceDepth;
  }
  if (resolved.maxInstances == 0) {
    resolved.maxInstances = defaults.maxInstances;
  }
  if (resolved.maxGeometryPoints == 0) {
    resolved.maxGeometryPoints = defaults.maxGeometryPoints;
  }
  if (resolved.maxGlyphs == 0) {
    resolved.maxGlyphs = defaults.maxGlyphs;
  }
  if (resolved.maxGeneratedElements == 0) {
    resolved.maxGeneratedElements = defaults.maxGeneratedElements;
  }
  if (resolved.maxSamplesPerTrack == 0) {
    resolved.maxSamplesPerTrack = defaults.maxSamplesPerTrack;
  }
  if (resolved.maxTotalSamples == 0) {
    resolved.maxTotalSamples = defaults.maxTotalSamples;
  }
  if (resolved.maxSubdivisionDepth == 0) {
    resolved.maxSubdivisionDepth = defaults.maxSubdivisionDepth;
  }
  if (resolved.maxCommonPeriodSegments == 0) {
    resolved.maxCommonPeriodSegments = defaults.maxCommonPeriodSegments;
  }
  if (resolved.maxRasterPixels == 0) {
    resolved.maxRasterPixels = defaults.maxRasterPixels;
  }
  if (resolved.maxRasterEdge == 0) {
    resolved.maxRasterEdge = defaults.maxRasterEdge;
  }
  if (resolved.maxEncodedBytes == 0) {
    resolved.maxEncodedBytes = defaults.maxEncodedBytes;
  }
  if (resolved.maxOutputBytes == 0) {
    resolved.maxOutputBytes = defaults.maxOutputBytes;
  }
  return resolved;
}

namespace {

SVGExportOptions NormalizeSVGExportOptions(const SVGExportOptions& options) {
  SVGExportOptions result = {};
  result.indent = ReadExportOption(options, offsetof(SVGExportOptions, indent), result.indent);
  result.staticPolicy =
      ReadExportOption(options, offsetof(SVGExportOptions, staticPolicy), result.staticPolicy);
  result.textMode =
      ReadExportOption(options, offsetof(SVGExportOptions, textMode), result.textMode);
  result.xmlDeclaration =
      ReadExportOption(options, offsetof(SVGExportOptions, xmlDeclaration), result.xmlDeclaration);
  result.fontConfig =
      ReadExportOption(options, offsetof(SVGExportOptions, fontConfig), result.fontConfig);
  result.diagnostics =
      ReadExportOption(options, offsetof(SVGExportOptions, diagnostics), result.diagnostics);
  result.budget = ReadExportOption(options, offsetof(SVGExportOptions, budget), result.budget);
  result.rasterScale =
      ReadExportOption(options, offsetof(SVGExportOptions, rasterScale), result.rasterScale);
  result.embedFontsAsWoff2 = ReadExportOption(
      options, offsetof(SVGExportOptions, embedFontsAsWoff2), result.embedFontsAsWoff2);
  result.outlineTextAsLayer = ReadExportOption(
      options, offsetof(SVGExportOptions, outlineTextAsLayer), result.outlineTextAsLayer);
  result.exportAnimation = ReadExportOption(options, offsetof(SVGExportOptions, exportAnimation),
                                            result.exportAnimation);
  result.includeProvenance = ReadExportOption(
      options, offsetof(SVGExportOptions, includeProvenance), result.includeProvenance);
  const size_t readableSize = std::min<size_t>(options.structSize, sizeof(SVGExportOptions));
  if (options.structSize != 0 && offsetof(SVGExportOptions, animation) <= readableSize &&
      sizeof(SVGAnimationOptions) <= readableSize - offsetof(SVGExportOptions, animation)) {
    result.animation = options.animation;
  }
  return result;
}

}  // namespace

static std::shared_ptr<SVGBuilder::Budget> CreateSVGXMLBudget(const SVGBudget& budget) {
  auto xmlBudget = std::make_shared<SVGBuilder::Budget>();
  xmlBudget->maxOutputBytes = budget.maxOutputBytes;
  xmlBudget->maxGeneratedElements = budget.maxGeneratedElements;
  xmlBudget->maxTagDepth = 512;
  return xmlBudget;
}

static void OpenSVGRoot(SVGBuilder& svg, const PAGXDocument& doc, const SVGExportOptions& options) {
  if (options.xmlDeclaration) {
    svg.appendDeclaration();
  }
  svg.openElement("svg");
  svg.addAttribute("xmlns", "http://www.w3.org/2000/svg");
  svg.addRequiredAttribute("width", doc.width);
  svg.addRequiredAttribute("height", doc.height);
  std::string viewBox = "0 0 " + FloatToString(doc.width) + " " + FloatToString(doc.height);
  svg.addAttribute("viewBox", viewBox);
  svg.closeElementStart();
}

static std::string NativeTrimProvenanceDrawId(const PAGXDocument& doc) {
  size_t layerIndex = 0;
  for (size_t index = 0; index < doc.layers.size(); index++) {
    if (doc.layers[index] != nullptr) {
      layerIndex = index;
    }
  }
  // Ready requires one root layer with [Rectangle, TrimPath, Stroke] contents: the rectangle is
  // element[0], the stroke is element[2], and the rectangle is the draw's origin.
  SVGDocumentDrawIdentityParts parts = {};
  parts.layerPath = "root/layer[" + std::to_string(layerIndex) + "]";
  parts.sourcePath = "/element[0]";
  parts.painterPath = "/element[2]";
  SVGDocumentProvenanceOriginRef origin = {};
  origin.path = "/element[0]";
  parts.origins.push_back(origin);
  return FormatSVGDocumentDrawIdentity(parts);
}

// Formats closeAtUs / durationUs as a plain decimal keyTime in (0, 1). Terminating quotients emit
// their exact digits; repeating quotients round after 17 significant fractional digits and drop
// trailing zeros so readers always see a readable decimal without an exponent.
static std::string FormatNativeTrimCloseRatio(int64_t closeAtUs, int64_t durationUs) {
  if (closeAtUs <= 0 || durationUs <= 0 || closeAtUs >= durationUs) {
    return "0";
  }
  constexpr int MAX_SIGNIFICANT_DIGITS = 17;
  const auto denominator = static_cast<uint64_t>(durationUs);
  uint64_t remainder = static_cast<uint64_t>(closeAtUs);
  std::string digits = {};
  int significantDigits = 0;
  bool sawNonZeroDigit = false;
  while (significantDigits < MAX_SIGNIFICANT_DIGITS) {
    remainder *= 10;
    const auto digit = static_cast<int>(remainder / denominator);
    remainder %= denominator;
    digits.push_back(static_cast<char>('0' + digit));
    if (digit != 0) {
      sawNonZeroDigit = true;
    }
    if (sawNonZeroDigit) {
      significantDigits++;
    }
    if (remainder == 0) {
      break;
    }
  }
  if (remainder != 0 && remainder * 2 >= denominator) {
    size_t index = digits.size();
    while (index > 0 && digits[index - 1] == '9') {
      digits[index - 1] = '0';
      index--;
    }
    if (index == 0) {
      return "1";
    }
    digits[index - 1]++;
  }
  while (!digits.empty() && digits.back() == '0') {
    digits.pop_back();
  }
  if (digits.empty()) {
    return "0";
  }
  return "0." + digits;
}

static void WriteNativeTrimReveal(SVGBuilder& body, const PAGXDocument& doc,
                                  const SVGExportOptions& options, SVGNativeTrimPlan* plan) {
  body.openElement("path");
  body.addRequiredAttribute("d", plan->pathData);
  body.addAttribute("fill", "none");
  body.addAttribute("stroke", ColorToSVGString(plan->strokeColor));
  body.addRequiredAttribute("stroke-width", plan->strokeWidth);
  body.addAttribute("stroke-linecap", "butt");
  body.addAttribute("stroke-linejoin", "miter");
  body.addAttribute("pathLength", "1");
  body.addAttribute("stroke-dasharray", "0 1");
  if (options.includeProvenance) {
    plan->provenanceDrawId = NativeTrimProvenanceDrawId(doc);
    body.addRequiredAttribute("data-pagx-draw-id", plan->provenanceDrawId);
  }
  body.closeElementStart();
  body.openElement("animate");
  body.addAttribute("attributeName", "stroke-dasharray");
  // Reaching "1 1" paints the full path; an early closure holds that value through the end.
  if (plan->closeAtUs < plan->durationUs) {
    body.addAttribute("values", "0 1;1 1;1 1");
    body.addAttribute("keyTimes",
                      "0;" + FormatNativeTrimCloseRatio(plan->closeAtUs, plan->durationUs) + ";1");
  } else {
    body.addAttribute("values", "0 1;1 1");
    body.addAttribute("keyTimes", "0;1");
  }
  body.addAttribute("begin", "0s");
  body.addAttribute("dur", FormatMicroseconds(plan->durationUs));
  body.addAttribute("calcMode", "linear");
  body.addAttribute("fill", "freeze");
  body.closeElementSelfClosing();
  // A frozen full-dash "1 1" leaves the closed-path start miter join unpainted in Chromium;
  // "0 0" removes the dash pattern so the closing frame renders as a solid closed stroke.
  body.openElement("set");
  body.addAttribute("attributeName", "stroke-dasharray");
  body.addAttribute("to", "0 0");
  body.addAttribute("begin", FormatMicroseconds(plan->closeAtUs));
  body.addAttribute("dur", "indefinite");
  body.addAttribute("fill", "freeze");
  body.closeElementSelfClosing();
  body.closeElement();
}

static std::string FinishSVGOutput(SVGBuilder& svg,
                                   const std::shared_ptr<SVGBuilder::Budget>& xmlBudget,
                                   const std::shared_ptr<SVGExportBudget>& sharedBudget,
                                   const SVGBudget& budget, const SVGExportOptions& options) {
  std::string result = svg.release();
  if (xmlBudget->failed || sharedBudget->failed() || result.size() > budget.maxOutputBytes) {
    if (options.diagnostics != nullptr) {
      const auto& failureReason = sharedBudget->failureReason();
      bool budgetFailure = result.size() > budget.maxOutputBytes || failureReason.empty() ||
                           failureReason.find("budget") != std::string::npos;
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = budgetFailure ? "budget-exceeded" : "animation-rejected";
      diagnostic.channelOrOutput = budgetFailure ? "totalOutputBytes" : "export";
      diagnostic.outputClass = "none";
      diagnostic.stateSource = "template-static";
      diagnostic.message =
          budgetFailure ? "SVG output exceeded maxOutputBytes; nothing is emitted." : failureReason;
      diagnostic.action = SVGDiagnosticAction::Rejected;
      options.diagnostics->push_back(std::move(diagnostic));
    }
    return {};
  }
  return result;
}

// Reserves every authored id before emission so generated ids cannot shadow a legal author anchor,
// including nodes owned by nested external documents.
static void ReserveDocumentIds(PAGXDocument* document, std::unordered_set<std::string>* reservedIds,
                               std::unordered_set<const PAGXDocument*>* visited) {
  if (document == nullptr || reservedIds == nullptr || visited == nullptr ||
      !visited->insert(document).second) {
    return;
  }
  for (const auto& node : document->nodes) {
    if (node == nullptr) {
      continue;
    }
    if (!node->id.empty()) {
      reservedIds->insert(node->id);
    }
    if (node->nodeType() == NodeType::Layer) {
      const auto* layer = static_cast<const Layer*>(node.get());
      ReserveDocumentIds(layer->externalDoc.get(), reservedIds, visited);
    }
  }
}

std::string SVGExporter::ToSVG(PAGXDocument& doc, const Options& options,
                               std::vector<std::string>* warnings) {
  const auto normalized = NormalizeSVGExportOptions(options);
  std::string outputViewError;
  if (!CheckOutputViewExportSupport(doc, "SVG", &outputViewError)) {
    if (warnings != nullptr) {
      warnings->push_back(outputViewError);
    }
    return {};
  }
  const SVGBudget budget = ResolveBudget(normalized.budget);
  auto sharedBudget = std::make_shared<SVGExportBudget>(budget);
  ScopedAllocationBudget sourceBudget(sharedBudget);
  if (!ValidateReachableInput(&doc, normalized, sharedBudget)) {
    if (warnings != nullptr) {
      warnings->push_back(sharedBudget->failureReason());
    }
    if (normalized.diagnostics != nullptr) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = sharedBudget->failureReason().find("budget exceeded") == 0
                                  ? "budget-exceeded"
                                  : "invalid-input";
      diagnostic.instancePath = sharedBudget->failureInstancePath();
      const auto* source = sharedBudget->failureNode();
      diagnostic.nodeId = source == nullptr ? std::string{} : source->id;
      diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
      diagnostic.channelOrOutput = "input";
      diagnostic.outputClass = "none";
      diagnostic.stateSource = "template-static";
      diagnostic.message = sharedBudget->failureReason();
      diagnostic.action = SVGDiagnosticAction::Rejected;
      normalized.diagnostics->push_back(std::move(diagnostic));
    }
    return {};
  }
  // Mirror PPTExporter: resolve the reachable layout before reading the matrix helpers.
  // BuildLayerMatrix composes each Layer's generated layout position outside its authored x / y
  // and transform, and BuildGroupMatrix reads each Group's renderPosition().
  const auto* effectiveFontConfig =
      normalized.fontConfig != nullptr ? normalized.fontConfig : &doc.fontConfig();
  // Layout products belong to this export: install the blocks before layout so a document that was
  // never laid out is measured into export-owned storage instead of mutating the caller's nodes.
  SVGLayoutOwnership layoutOwnership = {};
  std::unordered_set<const PAGXDocument*> laidOutDocuments = {};
  layoutOwnership.install(&doc, &laidOutDocuments);
  // Export owns a reachable-only layout: unmounted definitions must not be measured or activated.
  // Match the runtime's pixel snapping for layout-generated positions (constraints, container
  // layout, padding offsets). Elements whose placement the layout pass never assigns keep their
  // authored sub-pixel position through the preferredX/Y fallback in layoutBounds().
  doc.applyReachableLayout(effectiveFontConfig, true);
  if (!doc.isLayoutApplied() || doc.hasUnresolvedImports()) {
    return {};
  }
  bool bakeUnsupported = false;
  bool rejectUnsupported = false;
  switch (normalized.staticPolicy) {
    case SVGStaticExportPolicy::VectorOnly:
      bakeUnsupported = false;
      rejectUnsupported = true;
      break;
    case SVGStaticExportPolicy::PreserveAppearance:
      bakeUnsupported = true;
      rejectUnsupported = false;
      break;
    case SVGStaticExportPolicy::BestEffort:
      bakeUnsupported = false;
      rejectUnsupported = false;
      break;
  }
  bool convertTextToPath = false;
  bool nativeText = normalized.textMode == SVGTextExportMode::Native;
  // Clamp rasterScale to a sane range. 0 / negative would silently produce a zero-pixel surface
  // (the bake then fails and the exporter falls through to the vector path, contradicting the
  // PreserveAppearance policy). The upper bound keeps `static_cast<int>(ceilf(width * rasterScale))`
  // away from float→int implementation-defined behaviour on huge canvases. Range matches
  // HTMLExportOptions::rasterScale.
  float safeRasterScale = std::clamp(normalized.rasterScale, 0.01f, 4.0f);
  SVGNativeTrimPlan nativeTrimPlan = {};
  const SVGNativeTrimStatus nativeTrimStatus =
      PlanNativeTrimReveal(&doc, normalized, sharedBudget, warnings, &nativeTrimPlan);
  if (nativeTrimStatus == SVGNativeTrimStatus::Failed) {
    return {};
  }
  if (nativeTrimStatus == SVGNativeTrimStatus::Ready) {
    auto nativeXMLBudget = CreateSVGXMLBudget(budget);
    SVGBuilder nativeSVG(true, normalized.indent, 0, 4096, nativeXMLBudget);
    SVGBuilder nativeBody(true, normalized.indent, 1, 4096, nativeXMLBudget);
    OpenSVGRoot(nativeSVG, doc, normalized);
    WriteNativeTrimReveal(nativeBody, doc, normalized, &nativeTrimPlan);
    nativeSVG.addRawContent(nativeBody.release());
    nativeSVG.closeElement();  // </svg>
    return FinishSVGOutput(nativeSVG, nativeXMLBudget, sharedBudget, budget, normalized);
  }
  auto xmlBudget = CreateSVGXMLBudget(budget);
  SVGBuilder svg(true, normalized.indent, 0, 4096, xmlBudget);
  SVGBuilder defs(true, normalized.indent, 2, 4096, xmlBudget);
  SVGWriterContext context;
  context.budget = sharedBudget;
  context.xmlBudget = xmlBudget;
  // Reserve every authored id before anything is emitted, so a generated def id (grad0, mask0...)
  // can never shadow a name the document already uses, including nested external documents.
  std::unordered_set<const PAGXDocument*> visitedDocuments = {};
  ReserveDocumentIds(&doc, &context.reservedIds, &visitedDocuments);
  auto layoutContext = std::make_unique<LayoutContext>(effectiveFontConfig);

  // Pre-pass: resolve every active AnimationTimeline into per-node channel bindings. The writer
  // consults the plan at each emission point to inject SMIL children, so a document without
  // animations produces exactly the same output as before.
  context.sceneRuntime = SVGDocumentSceneRuntime::Make(&doc, normalized, warnings, sharedBudget);
  if (context.sceneRuntime == nullptr) {
    return {};
  }
  context.sceneFrame = context.sceneRuntime->PrepareFrame(0);
  if (context.sceneFrame == nullptr) {
    return {};
  }
  const auto* animationPlan = context.sceneRuntime->animationPlan();
  if (normalized.exportAnimation) {
    if (animationPlan != nullptr && animationPlan->rejected()) {
      if (normalized.diagnostics != nullptr) {
        SVGDiagnostic diagnostic = {};
        diagnostic.reasonCode = "animation-rejected";
        diagnostic.channelOrOutput = "animation";
        diagnostic.outputClass = "none";
        diagnostic.stateSource = "template-static";
        diagnostic.message =
            "animation policy Strict rejected a channel SVG cannot express; nothing is emitted.";
        diagnostic.action = SVGDiagnosticAction::Rejected;
        normalized.diagnostics->push_back(std::move(diagnostic));
      }
      return {};
    }
  }

  // Backdrop-dependent styles (BackgroundBlurStyle / GlassStyle) sample pixels drawn before the
  // layer. VectorOnly cannot add a replacement bitmap; PreserveAppearance plans closed composite
  // ranges instead of freezing the whole document, while BestEffort keeps the reported vector drop.
  const bool hasBackdropStyles =
      FrameHasActiveBackdropStyle(context.sceneFrame.get(), animationPlan);
  if (hasBackdropStyles && normalized.staticPolicy == SVGStaticExportPolicy::VectorOnly) {
    if (normalized.diagnostics != nullptr) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = "backdrop-requires-bake";
      diagnostic.channelOrOutput = "layerStyles";
      diagnostic.outputClass = "none";
      diagnostic.stateSource = "template-static";
      diagnostic.message =
          "backdrop-dependent layer styles need a closed replacement bitmap; the policy "
          "rejected it.";
      diagnostic.action = SVGDiagnosticAction::Rejected;
      normalized.diagnostics->push_back(std::move(diagnostic));
    }
    if (warnings != nullptr) {
      warnings->push_back(
          "root: backdrop-dependent layer styles need a closed replacement bitmap.");
    }
    return {};
  }

  // Pre-pass: build WOFF2 fonts for embedded vector fonts. Only Font resources whose first glyph
  // carries vector outline data (Glyph.path, no Glyph.image) participate — bitmap CBDT fonts
  // remain on the per-glyph <image> rendering path because per-glyph scales/skews cannot be
  // expressed in a plain SVG <text>. Each generated WOFF2 byte stream is base64-embedded as a
  // `data:font/woff2;base64,...` URI so the SVG remains self-contained, avoiding the external
  // resource directory the HTML exporter writes alongside the document. Each font gets a cmap
  // with verified Unicode mappings when all reachable texts agree; texts whose mapping is missing
  // or conflicting bake glyph outlines instead of falling back to placeholder characters.
  if (normalized.embedFontsAsWoff2 && !convertTextToPath && !nativeText) {
    // The font encoder consumes image resources through the same image cache as body emission.
    ScopedImageResourceCache woff2Resources(context.sceneRuntime->imageResourceCache(), nullptr,
                                            &doc);
    std::vector<Font*> fonts = {};
    std::vector<const Text*> reachableTexts = {};
    std::unordered_set<const PAGXDocument*> visitedDocs = {};
    std::unordered_set<const Layer*> visitedLayers = {};
    CollectReachableFonts(doc.layers, &visitedLayers, &visitedDocs, &fonts, &reachableTexts);
    std::unordered_set<const Font*> seenFonts = {};
    for (auto* font : fonts) {
      if (font == nullptr || !seenFonts.insert(font).second) {
        continue;
      }
      if (font->glyphs.empty() || !font->glyphs[0]) {
        continue;
      }
      // Skip bitmap fonts based on the first glyph: SVG <text> + CBDT works in browsers but not
      // in Inkscape / Preview, and per-glyph scales/skews still need the <image> path. Sticking
      // to vector fonts keeps the WOFF2 path coverage portable and predictable. The first-glyph
      // check is a fast-path filter ONLY on the bitmap dimension — we deliberately do NOT
      // reject a missing `path` here, because vector fonts are allowed to have blank/space
      // glyphs (e.g. .notdef) whose Glyph.path is null. BuildWoff2FromFont below performs a full
      // type-uniformity sweep over every glyph and returns empty when the font mixes path/image
      // entries, at which point the empty-result branch falls back to the per-glyph rendering
      // path.
      if (font->glyphs[0]->image != nullptr) {
        continue;
      }
      std::string fontId = "f" + std::to_string(context.woff2Fonts.size());
      Woff2UnicodeMap unicodeMapping = {};
      CollectFontUnicodeMapping(font, reachableTexts, &unicodeMapping);
      auto result =
          BuildWoff2FromFont(font, fontId, unicodeMapping.empty() ? nullptr : &unicodeMapping);
      if (result.woff2Data.empty()) {
        continue;
      }
      result.relativeUrl = "data:font/woff2;base64,";
      result.relativeUrl += Base64Encode(result.woff2Data.data(), result.woff2Data.size());
      context.woff2Fonts[font] = std::move(result);
      context.woff2FontOrder.push_back(font);
      context.woff2FontFaceDescriptors[font] = SummarizeFontFaceDescriptor(font, reachableTexts);
    }
  }

  SVGWriter writer(
      &defs, &context, normalized.indent, convertTextToPath, layoutContext.get(), &doc,
      bakeUnsupported, safeRasterScale, warnings, animationPlan, rejectUnsupported,
      normalized.exportAnimation && normalized.animation.policy == SVGAnimationPolicy::Strict,
      normalized.diagnostics, budget, nativeText, normalized);

  // Replacements are rendered before body output, so a failed plan never leaves a half-consumed
  // layer in the emitted document.
  if (normalized.staticPolicy == SVGStaticExportPolicy::PreserveAppearance &&
      !writer.prepareClosedCompositeBakes() && writer.rejected()) {
    writer.reportUnconsumedDeferredCandidates();
    return {};
  }

  OpenSVGRoot(svg, doc, normalized);

  SVGBuilder bodyContent(true, normalized.indent, 1, 4096, xmlBudget);
  for (size_t index = 0; index < doc.layers.size(); index++) {
    const auto* layer = doc.layers[index];
    if (layer == nullptr) {
      continue;
    }
    // A root-level layer that only defines another layer's mask is not visible content.
    if (writer.isMaskOwner(layer)) {
      continue;
    }
    auto layerPath = "root/layer[" + std::to_string(index) + "]";
    if (!layer->timelines.empty()) {
      writer.BeginLayerInstance("root");
      writer.writeLayer(bodyContent, layer, layerPath);
      writer.EndLayerInstance();
    } else {
      writer.writeLayer(bodyContent, layer, layerPath);
    }
  }
  writer.reportUnconsumedDeferredCandidates();
  if (writer.rejected()) {
    // A rejected track or budget must name its cause; an empty document without a reason leaves
    // the caller unable to distinguish invalid input from an unsupported output.
    auto failureReason = writer.rejectionReason();
    bool xmlBudgetFailure =
        xmlBudget->failed || sharedBudget->failed() || writer.hasXmlBudgetFailure();
    if (failureReason.empty() && xmlBudgetFailure) {
      failureReason = "SVG output exceeded maxOutputBytes; nothing is emitted.";
    }
    if (warnings != nullptr && !failureReason.empty()) {
      warnings->push_back("root: " + failureReason);
    }
    if (normalized.diagnostics != nullptr && !failureReason.empty()) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = xmlBudgetFailure ? "budget-exceeded" : "animation-rejected";
      diagnostic.channelOrOutput = xmlBudgetFailure ? "totalOutputBytes" : "animation";
      diagnostic.outputClass = "none";
      diagnostic.stateSource = "template-static";
      diagnostic.message = failureReason;
      diagnostic.action = SVGDiagnosticAction::Rejected;
      normalized.diagnostics->push_back(std::move(diagnostic));
    }
    return {};
  }

  std::string defsStr = defs.release();
  // Prepend @font-face rules to <defs> so embedded WOFF2 fonts are declared before any element
  // references them via font-family. Browsers tolerate <style> inside <defs>, and keeping the
  // rules in <defs> avoids a second top-level emission point.
  std::string fontFaceRules;
  if (!context.woff2Fonts.empty()) {
    // Walk woff2FontOrder rather than the unordered_map directly so the emitted @font-face rules
    // come out in registration order regardless of pointer-hash distribution. Without this,
    // identical PAGX inputs would produce byte-different SVGs across runs / platforms.
    for (const auto* font : context.woff2FontOrder) {
      const auto& result = context.woff2Fonts[font];
      // Mirror HTMLExporter::writeWoff2FontFaceRules: route the family name through
      // EscapeCssFontFamily so a hostile or accidental special character in `familyName` cannot
      // break out of the single-quoted CSS context. The current generator only ever produces
      // ASCII-safe identifiers (`pagx-font-<id>`), but escaping is a one-line defence and keeps
      // the SVG and HTML pipelines emitting identical strings for identical input.
      std::string rule = "@font-face{font-family:'" + EscapeCssFontFamily(result.familyName) +
                         "';src:url(" + result.relativeUrl + ") format('woff2')";
      const auto descriptorIt = context.woff2FontFaceDescriptors.find(font);
      if (descriptorIt != context.woff2FontFaceDescriptors.end()) {
        const auto& descriptor = descriptorIt->second;
        if (descriptor.hasWeight) {
          const auto weight = FormatCSSFontWeight(descriptor.weight);
          if (!weight.empty()) {
            rule += ";font-weight:" + weight;
          }
        }
        if (descriptor.hasItalic) {
          const auto style = FormatCSSFontStyle(descriptor.italic);
          if (!style.empty()) {
            rule += ";font-style:" + style;
          }
        }
      }
      rule += "}\n";
      fontFaceRules += rule;
    }
  }
  if (!defsStr.empty() || !fontFaceRules.empty()) {
    svg.openElement("defs");
    svg.closeElementStart();
    if (!fontFaceRules.empty()) {
      svg.openElement("style");
      svg.closeElementStart();
      svg.addRawContent(fontFaceRules);
      svg.closeElement();
    }
    if (!defsStr.empty()) {
      svg.addRawContent(defsStr);
    }
    svg.closeElement();
  }

  svg.addRawContent(bodyContent.release());

  svg.closeElement();  // </svg>
  return FinishSVGOutput(svg, xmlBudget, sharedBudget, budget, normalized);
}

bool SVGExporter::ToFile(PAGXDocument& document, const std::string& filePath,
                         const Options& options, std::vector<std::string>* warnings) {
  auto svgContent = ToSVG(document, options, warnings);
  if (svgContent.empty()) {
    return false;
  }
  std::error_code error = {};
  auto target = std::filesystem::path(filePath);
  if (target.filename().empty()) {
    return false;
  }
  auto directory = target.parent_path();
  if (directory.empty()) {
    directory = ".";
  }
  std::filesystem::path tempPath = {};
  std::FILE* file = nullptr;
  std::random_device random = {};
  for (size_t attempt = 0; attempt < 16; ++attempt) {
    auto suffix = std::to_string(random()) + "-" + std::to_string(random()) + "-" +
                  std::to_string(random()) + "-" + std::to_string(random());
    tempPath = directory / (target.filename().string() + ".tmp-" + suffix);
#ifdef _WIN32
    file = _wfopen(tempPath.c_str(), L"wbx");
#else
    file = std::fopen(tempPath.c_str(), "wbx");
#endif
    if (file != nullptr || errno != EEXIST) {
      break;
    }
  }
  if (file == nullptr) {
    return false;
  }
  bool success = !ShouldFailSvgFileStage("write");
  if (success) {
    success = std::fwrite(svgContent.data(), 1, svgContent.size(), file) == svgContent.size();
  }
  if (std::fflush(file) != 0 || ShouldFailSvgFileStage("flush")) {
    success = false;
  }
  if (std::fclose(file) != 0 || ShouldFailSvgFileStage("close")) {
    success = false;
  }
  if (!success || ShouldFailSvgFileStage("replace")) {
    std::filesystem::remove(tempPath, error);
    return false;
  }
  std::filesystem::rename(tempPath, target, error);
  if (error) {
    std::filesystem::remove(tempPath, error);
    return false;
  }
  return true;
}

}  // namespace pagx
