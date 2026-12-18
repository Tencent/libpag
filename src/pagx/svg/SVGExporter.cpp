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
#include "pagx/svg/SVGCompositePlan.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGEffectEmitter.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGNativeTrim.h"
#include "pagx/svg/SVGNoiseUtils.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/svg/SVGPreparedTrackCompiler.h"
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
#include "tgfx/layers/VectorDraw.h"
#include "tgfx/layers/VectorLayer.h"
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
  // The session shapes into its own glyph storage so the authored Text keeps the glyphs the host
  // already rendered from.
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

static std::string GetImageHref(const Image* image, SVGExportSession* session,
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
  if (session != nullptr) {
    result = session->resolveImage(image, consumer, limits, context, instancePath);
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
// tgfx ignores the mask entirely when the mask layer is hidden; match that instead of applying
// an empty or authored mask.
// True when any authored node in the subtree owns an animation binding. Layer-level channels are
// handled separately; gradient stops, painters and nested groups can animate without making the
// layer itself an animation host, and baking such a layer would freeze them.
static bool HasNodeAnimation(const SVGAnimationWriter& writer, const Node* node) {
  if (node == nullptr) {
    return false;
  }
  if (writer.BindingsFor(node) != nullptr) {
    return true;
  }
  switch (node->nodeType()) {
    case NodeType::Layer: {
      const auto* layer = static_cast<const Layer*>(node);
      if (HasNodeAnimation(writer, layer->mask)) {
        return true;
      }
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
    case NodeType::Group:
    case NodeType::TextBox: {
      for (const auto* element : static_cast<const Group*>(node)->elements) {
        if (HasNodeAnimation(writer, element)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Fill:
      return HasNodeAnimation(writer, static_cast<const Fill*>(node)->color);
    case NodeType::Stroke:
      return HasNodeAnimation(writer, static_cast<const Stroke*>(node)->color);
    case NodeType::ImagePattern:
      return writer.BindingsFor(node) != nullptr;
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      for (const auto* stop : static_cast<const Gradient*>(node)->colorStops) {
        if (HasNodeAnimation(writer, stop)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Text: {
      for (const auto* run : static_cast<const Text*>(node)->glyphRuns) {
        if (HasNodeAnimation(writer, run)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextModifier: {
      for (const auto* selector : static_cast<const TextModifier*>(node)->selectors) {
        if (HasNodeAnimation(writer, selector)) {
          return true;
        }
      }
      return false;
    }
    default:
      return false;
  }
}

// A folded transform is written onto the emitted elements, where an animated transform channel
// replaces rather than composes with it. Bodies with any binding keep their wrapper <g>.
static bool LayerBodyIsAnimated(const SVGAnimationWriter& writer, const Layer* layer) {
  return writer.HasLayerAnimates(layer) || HasNodeAnimation(writer, layer);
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

using TextOpacitySamples =
    std::vector<std::unordered_map<SVGPreparedLeafKey, double, SVGPreparedLeafKeyHash>>;
using TextLeafGlyphMap = std::unordered_map<SVGPreparedLeafKey, size_t, SVGPreparedLeafKeyHash>;
using TextMatrixSamples =
    std::vector<std::unordered_map<SVGPreparedLeafKey, tgfx::Matrix, SVGPreparedLeafKeyHash>>;

/** Static per-leaf inputs for the text transform certificate. */
struct TextTransformBase {
  tgfx::Point anchor = {};
  size_t glyphIndex = 0;
};

using TextTransformBaseMap =
    std::unordered_map<SVGPreparedLeafKey, TextTransformBase, SVGPreparedLeafKeyHash>;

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
  std::unique_ptr<SVGExportSession> session = nullptr;
  std::shared_ptr<const SVGFrameSnapshot> initialFrame = nullptr;
  // Structure snapshot keeps pre-built Repeater copies while other channels stay at t=0.
  std::shared_ptr<const SVGFrameSnapshot> preparedFrame = nullptr;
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
  // occurrence of an author id keeps its name; repeated composition instances get `_1`, `_2`... .
  // An illegal XML name maps to a fixed-prefix form that never shadows an authored id.
  std::string uniqueId(const std::string& desired) {
    if (desired.empty()) {
      return {};
    }
    auto normalized = NormalizeSVGId(desired);
    if (normalized == desired) {
      if (usedIds.insert(normalized).second) {
        return normalized;
      }
    } else if (reservedIds.count(normalized) == 0 && usedIds.insert(normalized).second) {
      return normalized;
    }
    for (int suffix = 1;; ++suffix) {
      auto candidate = normalized + "_" + std::to_string(suffix);
      if (reservedIds.count(candidate) == 0 && usedIds.insert(candidate).second) {
        return candidate;
      }
    }
  }

  // Returns a legal def id derived from `desired` without taking any authored id.
  std::string uniqueDefinitionId(const std::string& desired) {
    if (desired.empty()) {
      return {};
    }
    auto normalized = NormalizeSVGId(desired);
    if (reservedIds.count(normalized) == 0 && usedIds.insert(normalized).second) {
      return normalized;
    }
    for (int suffix = 1;; ++suffix) {
      auto candidate = normalized + "_" + std::to_string(suffix);
      if (reservedIds.count(candidate) == 0 && usedIds.insert(candidate).second) {
        return candidate;
      }
    }
  }

  // Ids the document already claims, collected once before any output is written.
  std::unordered_set<std::string> reservedIds = {};
  // Ids already emitted in this document.
  std::unordered_set<std::string> usedIds = {};

  // Font* → Woff2FontResult mapping. Populated by SVGExporter::ToSVG's pre-processing pass for
  // every embedded vector Font resource. The prepared emitter checks this mapping to decide whether
  // to render Text via the WOFF2 <text> path or fall back to the SVG <path> outline path.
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

//==============================================================================
// Distinguishes "nothing to certify" from a real certificate failure so Strict only rejects the
// latter.
enum class TextCertificateResult { NotApplicable, Certified, Failed };

// SVGWriter - encapsulates all SVG writing operations
//==============================================================================

// Collects the prepared draws of a vector layer so the writer can emit prepared shapes with the
// painter topology produced by the shared tgfx traversal instead of replaying element semantics.
struct PreparedDrawRecord {
  std::shared_ptr<tgfx::Shape> shape = nullptr;
  tgfx::Matrix matrix = {};
  float paintAlpha = 1.0f;
  const void* sourceTag = nullptr;
  const void* painterTag = nullptr;
};

class PreparedDrawCollector : public tgfx::VectorDrawSink {
 public:
  void drawShape(const tgfx::VectorDrawOp& op) override {
    PreparedDrawRecord record = {};
    record.shape = op.shape;
    record.matrix = op.matrix;
    record.paintAlpha = op.paints.empty() ? 1.0f : op.paints.front().color.alpha;
    record.sourceTag = op.sourceTag;
    record.painterTag = op.painterTag;
    draws.push_back(std::move(record));
    hasMultiplePaints = hasMultiplePaints || op.paints.size() > 1;
  }

  void drawGlyphRun(const tgfx::VectorDrawOp& /*op*/) override {
    hasGlyphRun = true;
  }

  void drawOwnGeometry(const tgfx::VectorDrawOp& /*op*/) override {
    hasOwnGeometry = true;
  }

  std::vector<PreparedDrawRecord> draws = {};
  bool hasGlyphRun = false;
  bool hasOwnGeometry = false;
  bool hasMultiplePaints = false;
};

static bool CompatibleSampledClock(const SVGAnimationBinding* primary,
                                   const SVGAnimationBinding* binding);
static bool MergeSampledClock(const std::vector<const SVGAnimationBinding*>& bindings,
                              double* totalSeconds, double* frameRate, bool* repeatIndefinite,
                              bool* paused);

struct SVGShadowOverrides {
  std::unordered_map<const Node*, bool> showBehind = {};
  std::unordered_map<const Node*, bool> shadowOnly = {};
};

class SVGWriter {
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
    _animWriter.setFrameOracle(_context->session.get());
    _animWriter.SetStrictPolicy(_animationStrict);
    _animWriter.SetDiagnostics(_diagnostics);
    _animWriter.SetImageHrefResolver(&SVGWriter::ResolveImageHrefCallback, this);
  }

  bool rejected() const {
    return _rejected || _animWriter.failed() ||
           (_context->budget != nullptr && _context->budget->failed()) ||
           (_context->xmlBudget != nullptr && _context->xmlBudget->failed);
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
  std::unique_ptr<SVGPreparedEmitter> _preparedEmitter = nullptr;
  std::unordered_set<const Node*> _authoredSources = {};
  std::unordered_set<const void*> _primitiveExclusions = {};
  // Actual instance scope currently being written, matching the session's instance paths.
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

  // Closed composite replacements, keyed by every layer path the patch consumes. A layer is either
  // fully replaced by the patch or partially consumed as an open ancestor whose own content is
  // already baked while its remaining children stay vector.
  struct CompositePatch {
    std::string href = {};
    tgfx::Rect region = tgfx::Rect::MakeEmpty();
    const tgfx::Layer* coordinateSpace = nullptr;
    bool emitted = false;
  };
  struct CompositeLayerUse {
    size_t patch = 0;
    bool fullyConsumed = false;
  };
  std::vector<CompositePatch> _compositePatches = {};
  std::unordered_map<std::string, CompositeLayerUse> _compositeLayerUses = {};

  // Group pose steps consumed by prepared leaves instead of a second authored walk.
  const std::vector<SVGGroupTransformStep>* _preparedGroupSteps = nullptr;
  SVGShadowOverrides* _shadowOverrides = nullptr;

  // Total transform applied to the mask layer body while a <mask> / <clipPath> def is being
  // written. Set by writeMaskOrClipDef so the content writers do not have to recompute it.
  Matrix _maskContentTransform = {};

  // Actual mask layer copy selected through the owner's runtime mask link. Using it keeps a shared
  // or cross-parent mask bound to the exact prepared draws the renderer consumes.
  const SVGInstanceLayerSnapshot* _maskBodySnapshot = nullptr;

  // True while emitting a <clipPath> body. Inside <clipPath> the inside/outside test is driven by
  // clip-rule, not fill-rule, so the even-odd flag has to be written under a different name.
  bool _clipPathContent = false;

  // True while emitting a <mask> or <clipPath> definition body. Layer sizes are not painted
  // geometry there, so those layers keep plain <g> containers instead of nested <svg> viewports.
  bool _definitionBody = false;

  std::string generateId(const std::string& prefix) {
    return _context->generateId(prefix);
  }

  void addWarning(std::string message, const char* reasonCode = "unsupported",
                  SVGDiagnosticAction action = SVGDiagnosticAction::Dropped,
                  const Node* source = nullptr) {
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
    resolved = GetImageHref(image, _context->session.get(), currentScopePath(),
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

  const LayerBuildResult& ensureBuildResult();

  // Bakes one isolated layer into a PNG. ValidEmpty is a successful no-contribution, while Failed
  // means the requested bake could not be produced at all and PreserveAppearance must reject.
  enum class RasterizeResult { Baked, ValidEmpty, Failed };

  RasterizeResult rasterizeLayerAsImage(SVGBuilder& out, const Layer* layer);
  bool renderLayerAsImage(const Layer* layer, ExternalMaskMode maskMode, tgfx::Rect* bounds,
                          std::string* href);

  // Tries one layer's closed source scope before the isolated masked-layer raster. Returns false
  // when the plan cannot splice this layer at the current output position.
  bool tryClosedLayerConsumption(SVGBuilder& out, const Layer* layer);

  // Plans and renders every closed composite consumption needed by backdrop-dependent styles.
  // PreserveAppearance rejects and only BestEffort keeps the explicitly degraded vector output.
  bool prepareClosedCompositeBakes();

  // Emits the raster patch for one consumption at the anchor layer's document position.
  void writeCompositePatch(SVGBuilder& out, size_t patchIndex, const std::string& layerPath);

  // Emits one replacement image, mapped from the consumption's coordinate space to `targetSpace`.
  bool writeCompositeImage(SVGBuilder& out, const std::string& href, const tgfx::Rect& region,
                           const tgfx::Layer* coordinateSpace, const tgfx::Layer* targetSpace);

  // Strict policies reject a missing closed bake; only BestEffort reports the dropped backdrop.
  void reportClosedCompositeFailure(const std::string& reason);

  // Result of the prepared-content path. Output and ValidEmpty mirror SVGPreparedEmitResult;
  // Unavailable means the prepared snapshot or resource cannot serve this layer, so the caller must
  // report the loss; Failed is a contract, budget or serialization failure that must reject.
  enum class PreparedWriteResult { Output, ValidEmpty, Unavailable, Failed };

  // True when the layer's prepared draws can be emitted for both placements, with every animated
  // content node hosted by a prepared track or sampled text path and every image pattern resolvable.
  bool canEmitPreparedContents(const Layer* layer) const;

  // Emits the layer contents by pairing every prepared draw in placement with its prepared
  // geometry and painter. ValidEmpty is a successful no-contribution; only Failed rejects.
  PreparedWriteResult writePreparedContents(
      SVGBuilder& out, const Layer* layer, float alpha, LayerPlacement placement,
      const std::vector<SVGGroupTransformStep>* groupSteps = nullptr);

  // Returns the text container whose animation the prepared draws must be wrapped in, if any.
  const Node* preparedWrapperNode(const Layer* layer) const;

  // Returns the single animated Group whose pose must decorate every prepared leaf, if any.
  const Group* preparedGroupTransform(const Layer* layer) const;

  // Emits one prepared placement inside the wrapper emitted for its container animation.
  PreparedWriteResult writeWrappedPreparedContents(SVGBuilder& out, const Layer* layer, float alpha,
                                                   LayerPlacement placement);

  /** Returns the prepared leaf emitter shared by every static layer in this export. */
  SVGPreparedEmitter& ensurePreparedEmitter();

  // Folds a wrapper's transform (and optional layer id) onto the elements the next body emits, so
  // callers can skip a container that would carry nothing else. endFoldedBodyTransform restores
  // the shared emitter.
  void beginFoldedBodyTransform(const Matrix& matrix, const std::string& layerId = {});
  void endFoldedBodyTransform();

  /** Collects TextModifier nodes whose alpha or transform channels animate inside this layer. */
  void collectAnimatedTextModifiers(const std::vector<Element*>& elements,
                                    std::vector<const TextModifier*>* modifiers) const;
  void collectAnimatedTextSelectors(const std::vector<Element*>& elements,
                                    std::vector<const RangeSelector*>* selectors) const;
  void collectTextModifiers(const std::vector<Element*>& elements,
                            std::vector<const TextModifier*>* modifiers) const;
  void collectAnimatedTextNodes(const std::vector<Element*>& elements,
                                std::vector<const Text*>* texts) const;
  bool hasTextAnimation(const Layer* layer) const;
  bool hasDiscreteTextAnimation(const Layer* layer) const;
  bool buildTextTracks(const Layer* layer);
  TextCertificateResult buildTextAlphaCertificate(const Layer* layer, const Text* text,
                                                  const std::vector<const TextModifier*>& modifiers,
                                                  const std::vector<double>& frames,
                                                  const TextOpacitySamples& opacitySamples,
                                                  const TextLeafGlyphMap& leafGlyphs,
                                                  double duration, double frameRate, bool periodic);
  TextCertificateResult buildTextTransformCertificate(
      const Layer* layer, const Text* text, const std::vector<const TextModifier*>& modifiers,
      const std::vector<double>& frames, const TextMatrixSamples& matrixSamples,
      const TextTransformBaseMap& bases, double duration, double frameRate, bool periodic);
  bool buildTextVariants(const Layer* layer);
  void writeTextVariants(SVGBuilder& out, const Layer* layer, float alpha);
  bool hasStructuralFilterAnimation(const Layer* layer) const;
  bool buildFilterVariants(const Layer* layer);
  void writeFilterStructureAnimates(SVGBuilder& out);
  using LeafOpacityTracks =
      std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafOpacityTrack, SVGPreparedLeafKeyHash>;
  using LeafTransformTracks =
      std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafTransformTrack, SVGPreparedLeafKeyHash>;
  using LeafPaintTracks =
      std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafPaintTrack, SVGPreparedLeafKeyHash>;
  LeafOpacityTracks _leafOpacityTracks = {};
  LeafTransformTracks _leafTransformTracks = {};
  LeafPaintTracks _leafPaintTracks = {};
  struct TextVariant {
    std::string key = {};
    std::shared_ptr<const SVGFrameSnapshot> frame = nullptr;
    LeafOpacityTracks opacity = {};
    LeafTransformTracks transform = {};
    LeafPaintTracks paint = {};
  };
  struct TextVariantSegment {
    double start = 0;
    double end = 0;
    size_t variant = 0;
  };
  bool buildVariantTracks(const Layer* layer, TextVariant* variant,
                          const std::vector<TextVariantSegment>& segments, size_t variantIndex,
                          double duration, double frameRate);
  std::vector<TextVariant> _textVariants = {};
  struct FilterVariant {
    std::string id = {};
    std::string state = {};
  };
  std::vector<FilterVariant> _filterVariants = {};
  std::vector<TextVariantSegment> _filterVariantSegments = {};
  double _filterVariantDurationSeconds = 0;
  LoopMode _filterVariantLoop = LoopMode::Once;
  bool _filterVariantPaused = false;
  std::vector<TextVariantSegment> _textVariantSegments = {};
  double _textVariantDurationSeconds = 0;
  LoopMode _textVariantLoop = LoopMode::Once;
  bool _textVariantPaused = false;

  /** Finds the session snapshot of a layer in the instance scope currently being written. */
  const SVGInstanceLayerSnapshot* preparedSnapshot(const Layer* layer) const;
  // True when the layer owns no child nodes and its prepared body is a single element, so the
  // layer itself can be written as that element instead of a wrapper <g>.
  bool layerEmitsSingleElement(const Layer* layer) const;
  // Resolves a layer that is not the one currently being written, such as a mask body or a shared
  // mask layer, to its single actual copy in the active scope.
  const SVGInstanceLayerSnapshot* scopedSnapshot(const Layer* layer) const;

  /** Returns the geometry radius a layer transform error acts on, in document pixels. */
  double layerTransformExtent(const Layer* layer) const;

  /** Writes the layer transform tracks with the document-space certificate extent applied. */
  size_t writeLayerTransformTracks(SVGBuilder& out, const Layer* layer);

  /** Emits the prepared draws of one static layer for one placement through the unified emitter. */
  PreparedWriteResult writePreparedSnapshot(SVGBuilder& out, const Layer* layer, float alpha,
                                            const SVGFrameSnapshot* snapshot,
                                            const LeafOpacityTracks* opacity,
                                            const LeafTransformTracks* transform,
                                            const LeafPaintTracks* paint, LayerPlacement placement);
  bool isSoftLightInnerShadowLayer(const Layer* layer) const;
  void writeSoftLightInnerShadowLayer(SVGBuilder& out, const Layer* layer);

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
                                      bool applyScrollRect = true);

  // Unavailable keeps the legacy aggregated filter, Emitted means the actual stack was written
  // natively (possibly as a proven no-op), Rejected means the policy refused the whole layer.
  enum class EffectDefsResult { Unavailable, Emitted, Rejected };
  EffectDefsResult writeNativeEffectDefs(const Layer* layer, std::string* filterId);
  EffectDefsResult rejectNativeEffectDefs(const Layer* layer, const std::string& reason);
  // Compiles every plan binding through the prepared writer's expression compiler.
  bool compileEffectTracks(const SVGNativeEffectPlan& plan,
                           std::vector<SVGEffectCompiledAttribute>* tracks, std::string* reason);
  tgfx::Rect effectSourceBounds(const SVGInstanceLayerSnapshot& snapshot) const;

  // Mask / clip-path defs
  using ContentWriter = void (SVGWriter::*)(SVGBuilder&, const Layer*);
  std::string writeMaskOrClipDef(const Layer* maskLayer, const Layer* owner, MaskType maskType);
  const SVGInstanceLayerSnapshot* actualMask(const Layer* owner) const;
  bool writePreparedMaskLayer(SVGBuilder& out, const SVGInstanceLayerSnapshot& snapshot,
                              const tgfx::Matrix& matrix, bool contour, bool root);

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
  void writePreparedClipPathContent(SVGBuilder& out, const Layer* layer, const Matrix& transform);
  void writeClipPathContentRecursive(SVGBuilder& out, const Layer* layer,
                                     const Matrix& parentMatrix = {});
  std::string writeMaskDef(const Layer* maskLayer, const Layer* owner,
                           MaskType maskType = MaskType::Alpha);
  std::string writeClipPathDef(const Layer* maskLayer, const Layer* owner);
  // Returns the actual parent layer of `layer` in the export session's instance graph, or nullptr
  // for top-level layers. writeMaskDef/writeClipPathDef use it to detect cross-parent mask
  // references, where the mask no longer shares the owner's parent space.
  const Layer* findLayerParent(const Layer* layer) const;

  /** Returns true when the layer is another layer's mask and must not be painted as content. */
  bool isMaskOwner(const Layer* layer) const;
  // Mirrors tgfx Layer::hasValidMask(): the mask must exist, be visible, differ from the owner and
  // resolve to the same top-level layer root.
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
  // Keep only the alpha channel: the shadow silhouette is the alpha of the previous stage's full
  // output, which may already carry its own color and offset.
  auto idx = std::to_string((*alphaIndex)++);
  std::string result = "chainAlpha" + idx;
  _defs->openElement("feColorMatrix");
  _defs->addAttribute("in", source);
  _defs->addAttribute("type", "matrix");
  _defs->addAttribute("values", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0");
  _defs->addAttribute("result", result);
  _defs->closeElementSelfClosing();
  return result;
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
        break;
      }
      case NodeType::DropShadowFilter: {
        auto shadow = static_cast<const DropShadowFilter*>(filter);
        if (hasTextureFilter) {
          // Texture makes filter order observable because DropShadow must consume the displaced
          // source. Preserve the established aggregate output for non-texture chains.
          writeDropShadowFilter(shadow, shadowIndex, currentSource);
        } else {
          // Filters chain: the shadow reads the alpha of the previous stage's complete output, so
          // a second shadow accumulates the first one's offset instead of restarting from the
          // source.
          std::string alphaInput = alphaChainInput(currentSource, &alphaIndex);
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
        break;
      }
      case NodeType::InnerShadowFilter: {
        auto shadow = static_cast<const InnerShadowFilter*>(filter);
        std::string alphaInput = alphaChainInput(currentSource, &alphaIndex);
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
        break;
      }
      case NodeType::ColorMatrixFilter:
        writeColorMatrixFilter(static_cast<const ColorMatrixFilter*>(filter), colorMatrixIndex,
                               currentSource);
        break;
      case NodeType::BlendFilter:
        writeBlendFilter(static_cast<const BlendFilter*>(filter), shadowIndex, currentSource);
        break;
      case NodeType::NoiseFilter:
        writeNoiseFilter(static_cast<const NoiseFilter*>(filter), noiseIndex, currentSource);
        break;
      case NodeType::TextureFilter:
        writeTextureFilter(static_cast<const TextureFilter*>(filter), textureIndex, currentSource);
        break;
      default:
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

  std::string filterId = generateId("filter");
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
static bool EffectChannelsHaveTargets(const SVGNativeEffectPlan& plan,
                                      const SVGInstanceLayerSnapshot& layer,
                                      const SVGFrameSnapshot& frame,
                                      const SVGAnimationPlan* animation) {
  if (animation == nullptr) {
    return true;
  }
  const std::vector<SVGEffectSnapshot>* groups[] = {&layer.filterSnapshots, &layer.styleSnapshots};
  for (const auto* group : groups) {
    for (const auto& snapshot : *group) {
      if (snapshot.source == nullptr ||
          !frame.IsBindingEndpoint(layer.instancePath, snapshot.source, snapshot.runtimeEndpoint)) {
        continue;
      }
      const auto* bindings = animation->BindingsFor(layer.instancePath, snapshot.source);
      if (bindings == nullptr) {
        continue;
      }
      for (const auto& binding : *bindings) {
        if (!binding.playing || binding.channel == nullptr) {
          continue;
        }
        bool covered = false;
        for (const auto& attribute : plan.bindings) {
          for (const auto& input : attribute.inputs) {
            if (input.channel == binding.channel) {
              covered = true;
              break;
            }
          }
          if (covered) {
            break;
          }
        }
        if (!covered) {
          return false;
        }
      }
    }
  }
  return true;
}

static bool EffectPlanIsNative(const SVGNativeEffectPlan& plan) {
  return plan.capability == SVGCapabilityClass::Native ||
         plan.capability == SVGCapabilityClass::Generated;
}

static std::string DescriptorEffectRejection(const std::vector<SVGEffectSnapshot>& snapshots) {
  for (const auto& snapshot : snapshots) {
    std::string reason = {};
    if (!SVGEffectHasDescriptorOutput(snapshot.type, &reason) && !reason.empty()) {
      return reason;
    }
  }
  return {};
}

tgfx::Rect SVGWriter::effectSourceBounds(const SVGInstanceLayerSnapshot& snapshot) const {
  tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
  for (const auto& op : snapshot.draws) {
    tgfx::Rect geometry = tgfx::Rect::MakeEmpty();
    if (op.shape != nullptr) {
      geometry = op.shape->getBounds();
    } else if (op.textBlob != nullptr) {
      geometry = op.textBlob->getBounds();
    }
    if (!geometry.isEmpty() && op.matrix.isFinite()) {
      bounds.join(op.matrix.mapRect(geometry));
    }
  }
  // Tight runtime bounds include child layers and painters that this layer's draws omit.
  if (snapshot.runtimeLayer != nullptr) {
    auto runtimeBounds = snapshot.runtimeLayer->getBounds(nullptr, true);
    if (!runtimeBounds.isEmpty()) {
      bounds.join(runtimeBounds);
    }
  }
  if (!std::isfinite(bounds.left) || !std::isfinite(bounds.top) || !std::isfinite(bounds.right) ||
      !std::isfinite(bounds.bottom)) {
    return tgfx::Rect::MakeEmpty();
  }
  return bounds;
}

bool SVGWriter::scrollRectNeedsClip(const Layer* layer) const {
  if (layer == nullptr || !layer->hasScrollRect) {
    return false;
  }
  // A content envelope that changes over time is not proved by one prepared frame.
  if (_animWriter.plan() != nullptr) {
    return true;
  }
  const auto* snapshot = preparedSnapshot(layer);
  if (snapshot == nullptr) {
    return true;
  }
  auto bounds = effectSourceBounds(*snapshot);
  const auto& scroll = layer->scrollRect;
  if (bounds.isEmpty() || !std::isfinite(scroll.x) || !std::isfinite(scroll.y) ||
      !std::isfinite(scroll.width) || !std::isfinite(scroll.height) || scroll.width < 0 ||
      scroll.height < 0) {
    return true;
  }
  constexpr float tolerance = 1e-3f;
  return bounds.left < scroll.x - tolerance || bounds.top < scroll.y - tolerance ||
         bounds.right > scroll.x + scroll.width + tolerance ||
         bounds.bottom > scroll.y + scroll.height + tolerance;
}

SVGWriter::EffectDefsResult SVGWriter::rejectNativeEffectDefs(const Layer* layer,
                                                              const std::string& reason) {
  auto name = layer->id.empty() ? std::string("(unnamed)") : layer->id;
  auto message = "layer '" + name + "' effects are not provably native: " + reason;
  if (_rejectUnsupported) {
    addWarning(message + " The static policy rejects the layer.", "effect-plan-unsupported",
               SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return EffectDefsResult::Rejected;
  }
  addWarning(message + " The legacy aggregated filter is kept as an explicit approximation.",
             "effect-plan-unsupported", SVGDiagnosticAction::Dropped, layer);
  return EffectDefsResult::Unavailable;
}

SVGWriter::EffectDefsResult SVGWriter::writeNativeEffectDefs(const Layer* layer,
                                                             std::string* filterId) {
  filterId->clear();
  const auto* snapshot = scopedSnapshot(layer);
  if (snapshot == nullptr ||
      (snapshot->filterSnapshots.empty() && snapshot->styleSnapshots.empty())) {
    return EffectDefsResult::Unavailable;
  }
  const auto* animation =
      _context->session == nullptr ? nullptr : _context->session->animationPlan();
  // Only effect attributes are compiled into tracks; a moving layer changes its filter region over
  // time, and the source bounds below are certified for the initial frame only.
  const bool contentAnimated = HasNodeAnimation(_animWriter, layer);
  if (contentAnimated) {
    return rejectNativeEffectDefs(
        layer, "the layer content animates so one full-time source bound is unproved.");
  }
  auto bounds = effectSourceBounds(*snapshot);
  if (bounds.isEmpty()) {
    return rejectNativeEffectDefs(layer, "the layer has no finite source bounds.");
  }
  auto documentMatrix = ToTGFX(accumulatedLayerMatrix(layer));
  SVGEffectNativeContext context = {};
  context.scope = snapshot->layerPath.empty() ? snapshot->instancePath : snapshot->layerPath;
  context.sourceInputId = "SourceGraphic";
  context.fullTimeBounds = bounds;
  // SVG filter lengths are layer user units, so no device or raster pixel scale applies.
  context.scale = 1;
  context.maxDocumentScale = documentMatrix.isFinite() ? documentMatrix.getMaxScale() : 0;
  context.frame = _context->initialFrame.get();
  context.animation = animation;
  // The bounds proof above is the reason the source is complete for the whole time range.
  context.inputs.fullTimeComplete = !contentAnimated;
  // The filter input is the same vector replay the static policy already certifies, so the effect
  // adds no further source channel error of its own.
  context.inputs.channelResidual = 0;
  // The layer <g> that carries the filter is itself the source, so its content/contour cannot also
  // be referenced as a viewport image, and no integer pixel grid, downsampling or spread evidence
  // exists. Kernel, sampling, style-input and spread proofs stay unavailable rather than assumed.
  context.inputs.viewportImages = false;
  context.inputs.sourcePixelGrid = false;
  context.inputs.noDownsampling = false;
  std::vector<SVGNativeEffectPlan> plans = {};
  if (!snapshot->filters.empty()) {
    auto plan = BuildSVGNativeFilterPlan(*snapshot, context, _context->budget);
    if (!EffectPlanIsNative(plan)) {
      auto descriptorReason = DescriptorEffectRejection(snapshot->filterSnapshots);
      if (!descriptorReason.empty()) {
        return rejectNativeEffectDefs(layer, descriptorReason);
      }
      return rejectNativeEffectDefs(layer, plan.reason);
    }
    if (!plan.noOp) {
      plans.push_back(std::move(plan));
    }
  }
  for (size_t index = 0; index < snapshot->styles.size(); index++) {
    auto plan = BuildSVGNativeStylePlan(*snapshot, index, context, _context->budget);
    if (!EffectPlanIsNative(plan)) {
      auto descriptorReason = DescriptorEffectRejection(snapshot->styleSnapshots);
      if (!descriptorReason.empty()) {
        return rejectNativeEffectDefs(layer, descriptorReason);
      }
      return rejectNativeEffectDefs(layer, plan.reason);
    }
    if (!plan.noOp) {
      plans.push_back(std::move(plan));
    }
  }
  if (plans.empty()) {
    return EffectDefsResult::Emitted;
  }
  // One layer <g> has a single filter attribute; plans are independent graphs rooted at
  // SourceGraphic, so a second plan cannot consume the previous plan's output.
  if (plans.size() > 1) {
    return rejectNativeEffectDefs(
        layer, "independent effect plans cannot compose into the single filter of one layer.");
  }
  auto& plan = plans.front();
  // Animated attributes are only native once every playing channel reached a primitive target.
  if (!EffectChannelsHaveTargets(plan, *snapshot, *_context->initialFrame, animation)) {
    return rejectNativeEffectDefs(
        layer, "an animated effect channel has no proved primitive attribute target.");
  }
  std::vector<SVGEffectCompiledAttribute> tracks = {};
  std::string compileReason = {};
  if (!compileEffectTracks(plan, &tracks, &compileReason)) {
    if (_context->budget != nullptr && _context->budget->failed()) {
      // An exhausted sample quota is an atomic export failure, not an approximable layer.
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' effect tracks exceed the shared export quota.",
                 "effect-plan-budget", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return EffectDefsResult::Rejected;
    }
    return rejectNativeEffectDefs(layer, compileReason);
  }
  if (!EmitSVGNativeEffectPlan(*_defs, plan, tracks, &_animWriter, _context->budget)) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' native effect defs failed their emission contract.",
               "effect-plan-emit", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return EffectDefsResult::Rejected;
  }
  *filterId = plan.filterId;
  return EffectDefsResult::Emitted;
}

bool SVGWriter::compileEffectTracks(const SVGNativeEffectPlan& plan,
                                    std::vector<SVGEffectCompiledAttribute>* tracks,
                                    std::string* reason) {
  if (plan.bindings.empty()) {
    return true;
  }
  // A local proof budget keeps an unprovable attribute a layer-level rejection instead of failing
  // the whole export; the accepted samples are still charged to the shared export quota below.
  SVGTrackBudget local = _animWriter.TrackBudget();
  local.shared = nullptr;
  local.failed = false;
  local.failureReason.clear();
  local.instancePath = currentScopePath();
  const auto before = local.totalSamples;
  if (!CompileSVGEffectAttributes(plan, &local, tracks)) {
    *reason = local.failureReason.empty()
                  ? "the effect attributes lack a continuous reconstruction proof."
                  : local.failureReason;
    return false;
  }
  const auto used = local.totalSamples - before;
  if (used > 0 &&
      (_context->budget == nullptr || !_context->budget->consume(SVGBudgetKind::Samples, used))) {
    *reason = "the effect tracks exceed the shared export sample quota.";
    return false;
  }
  return true;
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
  auto features = ProbeLayerFeaturesForSVG(maskLayer);
  tgfx::Rect bakedBounds = {};
  std::string bakedHref;
  bool baked = false;
  if (!isClipPath && _bakeUnsupported && features.hasTextureFilterUnsupportedChain) {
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
    defId = _context->uniqueDefinitionId(desired);
  }
  // A mask body can itself be masked. The inner def must exist before the outer <mask> start tag
  // is written, because a def cannot be nested inside another def's body.
  std::string nestedMaskId = {};
  if (!baked && !isClipPath && hasValidMask(maskLayer)) {
    nestedMaskId = writeMaskDef(maskLayer->mask, maskLayer, maskLayer->maskType);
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
                           _rejectUnsupported, _animationStrict, _diagnostics, _budget, _nativeText);
    nestedWriter._maskContentTransform = maskRelativeMatrix(maskLayer, owner);
    nestedWriter._maskBodySnapshot = actualMask(owner);
    if (nestedWriter._maskBodySnapshot == nullptr ||
        nestedWriter._maskBodySnapshot->source != maskLayer) {
      nestedWriter._maskBodySnapshot = scopedSnapshot(maskLayer);
    }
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

void SVGWriter::writeMaskContent(SVGBuilder& out, const Layer* layer) {
  // The <mask> element itself lives in the owner's parent space (we attach
  // mask="url(...)" on the layer's outer <g>, which has no transform). PAGX
  // semantics: the mask layer's own matrix participates in mask placement
  // (Layer::getMaskData computes mask->getRelativeMatrix3D(owner), which
  // when mask and owner share a parent reduces to mask->matrix). Wrap the
  // mask body in a <g transform="..."> so the mask layer's own left/top/
  // matrix moves the mask shape correctly without leaking onto the owner.
  // The mask body is placed in the owner's parent space. _maskContentTransform carries the full
  // relative matrix (mask -> common ancestor -> owner parent), which is exactly what
  // Layer::getRelativeMatrix3D(owner) computes, so a cross-parent mask no longer drifts.
  const SVGInstanceLayerSnapshot* snapshot = _maskBodySnapshot;
  if (snapshot == nullptr || snapshot->source != layer ||
      snapshot->instancePath != currentScopePath()) {
    snapshot = scopedSnapshot(layer);
  }
  const bool bestEffort = !_rejectUnsupported && !_bakeUnsupported;
  const bool preparedBody = snapshot != nullptr && layer->composition == nullptr &&
                            (layer->contents.empty() || !snapshot->draws.empty());
  if (!preparedBody && !bestEffort) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' mask content has no prepared draws under the selected static policy.",
               "mask-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return;
  }
  std::string transform = MatrixToSVGTransform(_maskContentTransform);
  std::string filterId;
  if (!layer->filters.empty() || !layer->styles.empty()) {
    filterId = writeFilterAndStyleDefs(layer->filters, layer->styles, layer, nullptr, false);
  }
  const char* blendStr =
      layer->blendMode != BlendMode::Normal ? BlendModeToSVGString(layer->blendMode) : nullptr;
  // A wrapper that only carries the placement matrix is redundant when the body has no child
  // layers: SVG lets every emitted element carry that matrix itself, so the mask keeps the same
  // geometry without a group that only exists to hold a transform. Animated bodies keep the group
  // because their transform channels replace, not extend, the element's own transform attribute.
  const bool maskBodyAnimated = LayerBodyIsAnimated(_animWriter, layer);
  const bool foldTransform = preparedBody && !maskBodyAnimated && !transform.empty() &&
                             layer->alpha >= 1.0f && filterId.empty() && blendStr == nullptr &&
                             _nestedMaskRef.empty() && layer->children.empty();
  bool needsWrapper = (!transform.empty() && !foldTransform) || layer->alpha < 1.0f ||
                      !filterId.empty() || blendStr != nullptr || !_nestedMaskRef.empty();
  if (needsWrapper) {
    out.openElement("g");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    if (layer->alpha < 1.0f) {
      out.addAttribute("opacity", FloatToString(layer->alpha));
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
  bool bodyWritten = false;
  if (preparedBody) {
    // Prepared draws stay in layer space; the wrapper above (or the folded base transform) supplies
    // the mask placement matrix.
    SVGLayerPathScope activePath(&_currentLayerPath, snapshot->layerPath);
    _animWriter.SetLayerContext(snapshot);
    if (foldTransform) {
      beginFoldedBodyTransform(_maskContentTransform);
    }
    bool hasBackgroundPaint = false;
    bool hasForegroundPaint = false;
    for (const auto& op : snapshot->draws) {
      for (const auto& paint : op.paints) {
        if (paint.placement == tgfx::LayerPlacement::Foreground) {
          hasForegroundPaint = true;
        } else {
          hasBackgroundPaint = true;
        }
      }
    }
    auto background = hasBackgroundPaint
                          ? writePreparedContents(out, layer, 1.0f, LayerPlacement::Background)
                          : PreparedWriteResult::ValidEmpty;
    auto foreground = PreparedWriteResult::ValidEmpty;
    if (hasForegroundPaint && (background == PreparedWriteResult::Output ||
                               background == PreparedWriteResult::ValidEmpty)) {
      foreground = writePreparedContents(out, layer, 1.0f, LayerPlacement::Foreground);
    }
    if (foldTransform) {
      endFoldedBodyTransform();
    }
    if (background == PreparedWriteResult::Failed || foreground == PreparedWriteResult::Failed) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' mask content failed its prepared draw contract.",
                 "mask-prepared-failed", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      bodyWritten = true;
    } else if (background == PreparedWriteResult::Unavailable ||
               foreground == PreparedWriteResult::Unavailable) {
      if (!bestEffort) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' mask content cannot be served by its prepared snapshot.",
                   "mask-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        bodyWritten = true;
      }
    } else {
      bodyWritten = true;
    }
  }
  if (!bodyWritten) {
    if (layer->composition != nullptr) {
      for (const auto* compLayer : layer->composition->layers) {
        writeLayer(out, compLayer);
      }
    } else {
      // A mask needs the alpha union of both placements; a per-layer bitmap here would be
      // transformed and alpha-weighted twice, so the body is dropped instead of reinterpreted.
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' mask content has no prepared draws and is dropped.",
                 "mask-prepared-dropped", SVGDiagnosticAction::Dropped, layer);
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
  writePreparedClipPathContent(out, layer, _maskContentTransform);
  for (const auto* child : layer->children) {
    writeClipPathContentRecursive(out, child, _maskContentTransform);
  }
}

void SVGWriter::writeClipPathContentRecursive(SVGBuilder& out, const Layer* layer,
                                              const Matrix& parentMatrix) {
  Matrix layerMatrix = BuildLayerMatrix(layer);
  Matrix combined = parentMatrix * layerMatrix;

  writePreparedClipPathContent(out, layer, combined);
  // The contour root keeps its own alpha, but a hidden or fully transparent descendant covers
  // nothing and must not enlarge the clip region.
  for (const auto* child : layer->children) {
    if (child == nullptr || !child->visible || child->alpha <= 0) {
      continue;
    }
    writeClipPathContentRecursive(out, child, combined);
  }
}

void SVGWriter::writePreparedClipPathContent(SVGBuilder& out, const Layer* layer,
                                             const Matrix& transform) {
  const bool bestEffort = !_rejectUnsupported && !_bakeUnsupported;
  const SVGInstanceLayerSnapshot* snapshot = _maskBodySnapshot;
  if (snapshot == nullptr || snapshot->source != layer ||
      snapshot->instancePath != currentScopePath()) {
    snapshot = scopedSnapshot(layer);
  }
  if (snapshot == nullptr) {
    if (!bestEffort) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' clip content has no prepared draws under the selected policy.",
                 "clip-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return;
    }
    // <clipPath> only accepts shapes, so a bitmap cannot replace the missing vector body.
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' clip content has no prepared draws and is dropped.",
               "clip-prepared-dropped", SVGDiagnosticAction::Dropped, layer);
    return;
  }
  // A wrapper that only carries this clip body's placement is redundant: SVG lets every emitted
  // element carry that matrix itself. Animated bodies keep the group because their transform
  // channels replace, not extend, the element's own transform attribute.
  const bool bodyAnimated = LayerBodyIsAnimated(_animWriter, layer);
  std::string transformString = MatrixToSVGTransform(transform);
  const bool foldTransform = !transformString.empty() && !bodyAnimated;
  bool wrapped = !transformString.empty() && !foldTransform;
  if (wrapped) {
    out.openElement("g");
    out.addAttribute("transform", transformString);
    out.closeElementStart();
  }
  SVGLayerPathScope activePath(&_currentLayerPath, snapshot->layerPath);
  _animWriter.SetLayerContext(snapshot);
  if (foldTransform) {
    beginFoldedBodyTransform(transform);
  }
  bool hasBackgroundPaint = false;
  bool hasForegroundPaint = false;
  for (const auto& op : snapshot->draws) {
    for (const auto& paint : op.paints) {
      if (paint.placement == tgfx::LayerPlacement::Foreground) {
        hasForegroundPaint = true;
      } else {
        hasBackgroundPaint = true;
      }
    }
  }
  auto background = hasBackgroundPaint
                        ? writeWrappedPreparedContents(out, layer, 1.0f, LayerPlacement::Background)
                        : PreparedWriteResult::ValidEmpty;
  auto foreground = PreparedWriteResult::ValidEmpty;
  if (hasForegroundPaint && (background == PreparedWriteResult::Output ||
                             background == PreparedWriteResult::ValidEmpty)) {
    foreground = writeWrappedPreparedContents(out, layer, 1.0f, LayerPlacement::Foreground);
  }
  if (foldTransform) {
    endFoldedBodyTransform();
  }
  if (wrapped) {
    out.closeElement();
  }
  if (background == PreparedWriteResult::Failed || foreground == PreparedWriteResult::Failed) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' clip content failed its prepared draw contract.",
               "clip-prepared-failed", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return;
  }
  if (background == PreparedWriteResult::Unavailable ||
      foreground == PreparedWriteResult::Unavailable) {
    if (!bestEffort) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' clip content cannot be served by its prepared snapshot.",
                 "clip-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return;
    }
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' clip content cannot be served by its prepared snapshot and is dropped.",
               "clip-prepared-dropped", SVGDiagnosticAction::Dropped, layer);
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
  if (layer == nullptr || _context->initialFrame == nullptr) {
    return nullptr;
  }
  const auto* snapshot = scopedSnapshot(layer);
  if (snapshot == nullptr || snapshot->parentLayer >= _context->initialFrame->layers.size()) {
    return nullptr;
  }
  return _context->initialFrame->layers[snapshot->parentLayer].source;
}

std::string SVGWriter::maskSpaceKey(const Layer* owner) const {
  if (owner == nullptr || _context->initialFrame == nullptr) {
    return {};
  }
  const auto* snapshot = scopedSnapshot(owner);
  if (snapshot == nullptr) {
    return {};
  }
  if (snapshot->parentLayer < _context->initialFrame->layers.size()) {
    return _context->initialFrame->layers[snapshot->parentLayer].layerPath;
  }
  return "root:" + snapshot->instancePath;
}

bool SVGWriter::isMaskOwner(const Layer* layer) const {
  if (layer == nullptr || _context->initialFrame == nullptr) {
    return false;
  }
  // Every actual copy of this authored node in the current scope must be consumed as a mask; a
  // copy that another layer still paints stays visible. The lookup cannot depend on the current
  // layer path because callers test children before descending into them.
  bool found = false;
  for (const auto& candidate : _context->initialFrame->layers) {
    if (candidate.source != layer || candidate.runtimeLayer == nullptr ||
        candidate.instancePath != currentScopePath()) {
      continue;
    }
    found = true;
    bool usedAsMask = false;
    for (const auto& owner : _context->initialFrame->layers) {
      if (owner.instancePath == candidate.instancePath && owner.runtimeLayer != nullptr &&
          owner.runtimeLayer->mask() == candidate.runtimeLayer) {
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

const SVGInstanceLayerSnapshot* SVGWriter::actualMask(const Layer* owner) const {
  const auto* snapshot = scopedSnapshot(owner);
  if (snapshot == nullptr || snapshot->maskLayer >= _context->initialFrame->layers.size()) {
    return nullptr;
  }
  const auto* mask = &_context->initialFrame->layers[snapshot->maskLayer];
  return mask->runtimeLayer != nullptr && _context->initialFrame->root->contains(mask->runtimeLayer)
             ? mask
             : nullptr;
}

bool SVGWriter::hasValidMask(const Layer* layer) const {
  const auto* snapshot = scopedSnapshot(layer);
  if (snapshot == nullptr || snapshot->runtimeLayer == nullptr ||
      _context->initialFrame->root == nullptr) {
    return false;
  }
  // A hidden authored mask is ignored by the renderer even though the runtime build makes the
  // mask layer visible for tgfx's hasValidMask check.
  if (layer->mask != nullptr && !layer->mask->visible) {
    return false;
  }
  auto mask = snapshot->runtimeLayer->mask();
  if (mask == nullptr && layer->mask != nullptr) {
    // tgfx allows one mask owner at a time, but the authored document may share one mask Layer
    // between owners; the export keeps the shared def and references it from every owner.
    const auto* maskSnapshot = scopedSnapshot(layer->mask);
    if (maskSnapshot != nullptr) {
      mask = maskSnapshot->runtimeLayer;
    }
  }
  bool valid = mask != nullptr && mask != snapshot->runtimeLayer && mask->visible() &&
               _context->initialFrame->root->contains(snapshot->runtimeLayer) &&
               _context->initialFrame->root->contains(mask);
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
    _defs->addAttribute("flood-opacity", FloatToString(color.alpha));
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
    style += FloatToString(color.alpha);
    style += ';';
    _defs->addAttribute("style", style);
  }
  _defs->closeElementSelfClosing();
}

const LayerBuildResult& SVGWriter::ensureBuildResult() {
  _buildResult.layerMap.clear();
  _buildResult.root = _context->initialFrame == nullptr ? nullptr : _context->initialFrame->root;
  if (_context->initialFrame != nullptr) {
    for (const auto& layer : _context->initialFrame->layers) {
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
  // A closed consumption keeps the layer's real mask/alpha/effect closure; the isolated masked
  // bake below remains for positions the plan cannot close at this output point. Texture layers
  // use the bounded isolated raster so the replacement image keeps integer placement bounds.
  const bool hasTextureFilter =
      std::any_of(layer->filters.begin(), layer->filters.end(), IsTextureFilterNode);
  if (!hasTextureFilter && tryClosedLayerConsumption(out, layer)) {
    return RasterizeResult::Baked;
  }
  auto& buildResult = ensureBuildResult();
  auto layerIt = buildResult.layerMap.find(layer);
  if (layerIt != buildResult.layerMap.end() && layerIt->second != nullptr &&
      layer->contents.empty() && layer->children.empty() && layer->composition == nullptr) {
    auto coordinateSpace = layerIt->second->parent() != nullptr
                               ? layerIt->second->parent()
                               : buildResult.root.get();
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

// Closed composite planning reserves only what the shared export still owns, so a BestEffort
// attempt cannot poison the document budget when the plan is abandoned.
static SVGBudget CompositePlanBudgetLimits(const std::shared_ptr<SVGExportBudget>& shared) {
  SVGBudget limits = shared->limits;
  limits.maxGeneratedElements = shared->remaining(SVGBudgetKind::GeneratedElements);
  limits.maxGeometryPoints = shared->remaining(SVGBudgetKind::GeometryPoints);
  limits.maxGlyphs = shared->remaining(SVGBudgetKind::Glyphs);
  limits.maxRasterPixels = shared->remaining(SVGBudgetKind::RasterPixels);
  limits.maxEncodedBytes = shared->remaining(SVGBudgetKind::EncodedBytes);
  return limits;
}

static bool CommitCompositePlanBudget(const std::shared_ptr<SVGExportBudget>& shared,
                                      const SVGExportBudget& local) {
  return shared->consume(SVGBudgetKind::GeneratedElements,
                         local.used(SVGBudgetKind::GeneratedElements)) &&
         shared->consume(SVGBudgetKind::GeometryPoints,
                         local.used(SVGBudgetKind::GeometryPoints)) &&
         shared->consume(SVGBudgetKind::Glyphs, local.used(SVGBudgetKind::Glyphs)) &&
         shared->consume(SVGBudgetKind::RasterPixels, local.used(SVGBudgetKind::RasterPixels)) &&
         shared->consume(SVGBudgetKind::EncodedBytes, local.used(SVGBudgetKind::EncodedBytes));
}

// A scope that starts inside the range but closes after it stays half-vector. Its own group effects
// would then apply to the unconsumed remainder a second time, so only plain containers are legal.
static bool CompositeConsumptionHasOpenAncestorEffects(const SVGCompositePlan& plan,
                                                       const SVGCompositeConsumption& consumption) {
  for (const auto& scope : plan.scopes) {
    if (scope.firstEvent < consumption.firstEvent || scope.firstEvent >= consumption.endEvent ||
        scope.endEvent <= consumption.endEvent) {
      continue;
    }
    if (!scope.runtimeLayer->layerStyles().empty() || !scope.runtimeLayer->filters().empty()) {
      return true;
    }
  }
  return false;
}

void SVGWriter::reportClosedCompositeFailure(const std::string& reason) {
  if (_bakeUnsupported || _rejectUnsupported) {
    addWarning("closed composite bake failed: " + reason +
                   " The static policy rejects the document instead of freezing it.",
               "backdrop-composite", SVGDiagnosticAction::Rejected);
    _rejected = true;
    return;
  }
  addWarning("closed composite bake was not produced: " + reason +
                 " The backdrop effect is dropped instead of baking the whole document.",
             "backdrop-composite", SVGDiagnosticAction::Dropped);
}

bool SVGWriter::writeCompositeImage(SVGBuilder& out, const std::string& href,
                                    const tgfx::Rect& region, const tgfx::Layer* coordinateSpace,
                                    const tgfx::Layer* targetSpace) {
  if (href.empty() || region.isEmpty()) {
    return true;
  }
  tgfx::Matrix matrix = tgfx::Matrix::I();
  if (coordinateSpace != nullptr && targetSpace != nullptr && coordinateSpace != targetSpace) {
    matrix = coordinateSpace->getRelativeMatrix(targetSpace);
  }
  if (!matrix.isFinite()) {
    addWarning("closed composite patch has a non-finite placement transform.", "backdrop-composite",
               SVGDiagnosticAction::Rejected);
    _rejected = true;
    return false;
  }
  out.openElement("g");
  auto transform = MatrixToSVGTransform(FromTGFX(matrix));
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.closeElementStart();
  out.openElement("image");
  out.addAttribute("href", href);
  out.addRequiredAttribute("x", region.left);
  out.addRequiredAttribute("y", region.top);
  out.addRequiredAttribute("width", region.width());
  out.addRequiredAttribute("height", region.height());
  out.closeElementSelfClosing();
  out.closeElement();
  return true;
}

void SVGWriter::writeCompositePatch(SVGBuilder& out, size_t patchIndex,
                                    const std::string& layerPath) {
  if (patchIndex >= _compositePatches.size()) {
    return;
  }
  auto& patch = _compositePatches[patchIndex];
  if (patch.emitted) {
    return;
  }
  patch.emitted = true;
  const tgfx::Layer* targetSpace = nullptr;
  if (_context->initialFrame != nullptr) {
    const auto* snapshot = _context->initialFrame->LookupLayer(layerPath);
    if (snapshot != nullptr && snapshot->runtimeLayer != nullptr) {
      targetSpace = snapshot->runtimeLayer->parent();
    }
    if (targetSpace == nullptr) {
      targetSpace = _context->initialFrame->root.get();
    }
  }
  writeCompositeImage(out, patch.href, patch.region, patch.coordinateSpace, targetSpace);
}

bool SVGWriter::prepareClosedCompositeBakes() {
  // BestEffort and VectorOnly never add effect bitmaps; only PreserveAppearance may bake a
  // complete closed region, and it must reject instead of silently degrading.
  if (!_bakeUnsupported) {
    return true;
  }
  auto frame = _context->initialFrame;
  if (frame == nullptr || _context->session == nullptr || _context->budget == nullptr) {
    reportClosedCompositeFailure("the export session owns no source frame.");
    return false;
  }
  std::vector<SVGCompositeRequest> requests = {};
  for (const auto& layer : frame->layers) {
    for (const auto& style : layer.styleSnapshots) {
      if (style.type != NodeType::BackgroundBlurStyle && style.type != NodeType::GlassStyle) {
        continue;
      }
      SVGCompositeRequest request = {};
      request.layerPath = layer.layerPath;
      request.requiresBackdrop = true;
      request.allowExternalTransformAlpha = false;
      request.purpose = SVGCompositePurpose::StaticReplacement;
      requests.push_back(std::move(request));
      break;
    }
  }
  if (requests.empty()) {
    return true;
  }
  auto budget = std::make_shared<SVGExportBudget>(CompositePlanBudgetLimits(_context->budget));
  SVGCompositePlan plan = {};
  std::vector<std::string> planWarnings = {};
  if (!BuildSVGCompositePlan(frame, requests, _context->session->animationPlan(), _exportOptions,
                             budget, &plan, &planWarnings)) {
    reportClosedCompositeFailure(planWarnings.empty() ? budget->failureReason()
                                                      : planWarnings.front());
    return false;
  }
  for (const auto& consumption : plan.consumptions) {
    if (consumption.needsAnimationCompilation || consumption.needsExternalAnimationCompilation) {
      reportClosedCompositeFailure("the closed range owns unproved dynamic dependencies.");
      return false;
    }
    if (CompositeConsumptionHasOpenAncestorEffects(plan, consumption)) {
      reportClosedCompositeFailure("an open ancestor would apply its group effects twice.");
      return false;
    }
  }
  std::vector<CompositePatch> patches = {};
  std::unordered_map<std::string, CompositeLayerUse> uses = {};
  for (size_t index = 0; index < plan.consumptions.size(); index++) {
    const auto& consumption = plan.consumptions[index];
    auto raster =
        RenderSVGCompositeConsumption(&_gpu, _context->session.get(), plan, index, 0, _rasterScale);
    auto state = raster.resource.state;
    if (state != ResourceState::Ready && state != ResourceState::ValidEmpty) {
      reportClosedCompositeFailure(raster.resource.reason.empty()
                                       ? "the closed raster produced no replacement patch."
                                       : raster.resource.reason);
      return false;
    }
    CompositePatch patch = {};
    patch.region = raster.replacementRegion;
    patch.coordinateSpace = plan.scopes[consumption.coordinateScope].runtimeLayer.get();
    if (state == ResourceState::Ready && raster.resource.encodedData != nullptr) {
      patch.href = "data:image/png;base64," + Base64Encode(raster.resource.encodedData->bytes(),
                                                           raster.resource.encodedData->size());
    }
    patches.push_back(std::move(patch));
    for (size_t scopeIndex = 0; scopeIndex < plan.scopes.size(); scopeIndex++) {
      const auto& scope = plan.scopes[scopeIndex];
      if (scope.frameLayer == std::numeric_limits<size_t>::max() || scope.inputOnly ||
          scope.firstEvent >= consumption.endEvent || scope.firstEvent < consumption.firstEvent) {
        continue;
      }
      const bool fullyConsumed = scope.endEvent <= consumption.endEvent;
      CompositeLayerUse use = {};
      use.patch = index;
      use.fullyConsumed = fullyConsumed;
      uses[plan.ownedFrame->layers[scope.frameLayer].layerPath] = use;
    }
  }
  if (!CommitCompositePlanBudget(_context->budget, *budget)) {
    reportClosedCompositeFailure(_context->budget->failureReason());
    return false;
  }
  _compositePatches = std::move(patches);
  _compositeLayerUses = std::move(uses);
  addWarning("backdrop-dependent layers were replaced by " +
                 std::to_string(_compositePatches.size()) +
                 " closed composite patch(es); consumed source content is not emitted twice.",
             "backdrop-composite", SVGDiagnosticAction::Approximated);
  return true;
}

bool SVGWriter::tryClosedLayerConsumption(SVGBuilder& out, const Layer* layer) {
  const auto* snapshot = scopedSnapshot(layer);
  if (snapshot == nullptr || snapshot->layerPath.empty() || _context->session == nullptr ||
      _context->initialFrame == nullptr || _context->budget == nullptr ||
      _context->budget->failed()) {
    return false;
  }
  SVGCompositeRequest request = {};
  request.layerPath = snapshot->layerPath;
  request.requiresBackdrop = false;
  request.allowExternalTransformAlpha = false;
  request.purpose = SVGCompositePurpose::StaticReplacement;
  auto budget = std::make_shared<SVGExportBudget>(CompositePlanBudgetLimits(_context->budget));
  SVGCompositePlan plan = {};
  if (!BuildSVGCompositePlan(_context->initialFrame, {request}, _context->session->animationPlan(),
                             _exportOptions, budget, &plan, nullptr) ||
      plan.consumptions.size() != 1) {
    return false;
  }
  const auto& consumption = plan.consumptions.front();
  if (consumption.prefix || consumption.needsAnimationCompilation ||
      consumption.needsExternalAnimationCompilation ||
      CompositeConsumptionHasOpenAncestorEffects(plan, consumption)) {
    return false;
  }
  auto raster =
      RenderSVGCompositeConsumption(&_gpu, _context->session.get(), plan, 0, 0, _rasterScale);
  if (raster.resource.state == ResourceState::ValidEmpty) {
    return true;
  }
  if (raster.resource.state != ResourceState::Ready || raster.resource.encodedData == nullptr) {
    return false;
  }
  if (!CommitCompositePlanBudget(_context->budget, *budget)) {
    _rejected = true;
    return false;
  }
  auto href = "data:image/png;base64," + Base64Encode(raster.resource.encodedData->bytes(),
                                                      raster.resource.encodedData->size());
  const tgfx::Layer* targetSpace =
      snapshot->runtimeLayer == nullptr ? nullptr : snapshot->runtimeLayer->parent();
  return writeCompositeImage(out, href, raster.replacementRegion,
                             plan.scopes[consumption.coordinateScope].runtimeLayer.get(),
                             targetSpace);
}

//==============================================================================
// SVGWriter – element list and layer writing
//==============================================================================

// A pattern must resolve to bytes the prepared chain can measure and emit: it consumes the runtime
// image and cannot embed an authored payload it cannot size. Mirror and Clamp also need a rendered
// tile, which the authored bake path already owns, so both cases fall back to keep their semantics.
static bool PreparedPatternImageUsable(const ImagePattern* pattern) {
  if (pattern == nullptr || pattern->image == nullptr) {
    return false;
  }
  if (pattern->tileModeX == TileMode::Mirror || pattern->tileModeY == TileMode::Mirror ||
      pattern->tileModeX == TileMode::Clamp || pattern->tileModeY == TileMode::Clamp) {
    return false;
  }
  if (pattern->image->getRuntimeImage() != nullptr) {
    return true;
  }
  int width = 0;
  int height = 0;
  return GetImageDimensions(pattern->image, &width, &height);
}

static bool PreparedColorSourceUsable(const ColorSource* source) {
  if (source == nullptr || source->nodeType() != NodeType::ImagePattern) {
    return true;
  }
  return PreparedPatternImageUsable(static_cast<const ImagePattern*>(source));
}

// True when an animated content node can keep the prepared host: the emitted primitive carries both
// its frozen attributes and the native tracks compiled for the authored source. Geometry channels of
// a Rectangle or Ellipse and any Fill / Stroke paint channel qualify; unsupported nodes make the
// whole layer unavailable rather than falling back to a second interpreter.
// A layer keeps the prepared draw chain unless one of its own content nodes hosts an animation.
// Layer-level channels (transform, alpha, visibility, filters, styles, mask, scroll, blend) live on
// the wrapping groups and stay orthogonal to the prepared leaves.
static bool HasContentAnimation(const SVGAnimationWriter& writer, const Layer* layer) {
  for (const auto* element : layer->contents) {
    if (HasNodeAnimation(writer, element)) {
      return true;
    }
  }
  return false;
}

static bool IsPreparedHostAnimation(const SVGAnimationWriter& writer, const Element* element) {
  auto* bindings = writer.BindingsFor(element);
  if (bindings == nullptr) {
    return true;
  }
  switch (element->nodeType()) {
    case NodeType::Rectangle:
    case NodeType::Ellipse:
      return writer.HasShapeGeometryAnimates(element);
    case NodeType::Path:
      return writer.HasPathPointAnimates(element);
    case NodeType::Polystar:
      return writer.HasPolystarDataAnimates(element);
    case NodeType::Fill:
      return writer.HasPainterAnimates(static_cast<const Fill*>(element), nullptr);
    case NodeType::Stroke:
      return writer.HasPainterAnimates(nullptr, static_cast<const Stroke*>(element));
    case NodeType::Group:
      return true;
    case NodeType::TextBox:
      return writer.HasGroupAnimates(static_cast<const TextBox*>(element));
    case NodeType::Text:
      return writer.HasTextPositionAnimates(element);
    case NodeType::Repeater:
      return writer.HasRepeaterCopiesAnimates(static_cast<const Repeater*>(element));
    default:
      return false;
  }
}

static bool HasHostedColorAnimation(const SVGAnimationWriter& writer,
                                    const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Group) {
      if (HasHostedColorAnimation(writer, static_cast<const Group*>(element)->elements)) {
        return true;
      }
      continue;
    }
    if (element->nodeType() == NodeType::TextBox) {
      if (HasHostedColorAnimation(writer, static_cast<const TextBox*>(element)->elements)) {
        return true;
      }
      continue;
    }
    const ColorSource* source = nullptr;
    if (element->nodeType() == NodeType::Fill) {
      source = static_cast<const Fill*>(element)->color;
    } else if (element->nodeType() == NodeType::Stroke) {
      source = static_cast<const Stroke*>(element)->color;
    }
    if (source == nullptr) {
      continue;
    }
    if (source->nodeType() == NodeType::SolidColor) {
      if (writer.BindingsFor(source) != nullptr) {
        return true;
      }
      continue;
    }
    auto type = source->nodeType();
    if (type != NodeType::LinearGradient && type != NodeType::RadialGradient &&
        type != NodeType::ConicGradient && type != NodeType::DiamondGradient) {
      continue;
    }
    if (writer.BindingsFor(source) != nullptr) {
      return true;
    }
    for (const auto* stop : static_cast<const Gradient*>(source)->colorStops) {
      if (stop != nullptr && writer.BindingsFor(stop) != nullptr) {
        return true;
      }
    }
  }
  return false;
}

static bool CanHostPreparedAnimation(const SVGAnimationWriter& writer,
                                     const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      return false;
    }
    if (!IsPreparedHostAnimation(writer, element)) {
      return false;
    }
    if (element->nodeType() == NodeType::Group &&
        !CanHostPreparedAnimation(writer, static_cast<const Group*>(element)->elements)) {
      return false;
    }
    if (element->nodeType() == NodeType::TextBox &&
        !CanHostPreparedAnimation(writer, static_cast<const TextBox*>(element)->elements)) {
      return false;
    }
  }
  return true;
}

// A structure modifier recomputes the contour, so it cannot be reduced to a primitive channel.
// Trim / RoundCorner / MergePath own those events and must be re-baked per probe.
static bool HasStructureModifier(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::TrimPath || type == NodeType::RoundCorner ||
        type == NodeType::MergePath) {
      return true;
    }
    if (type == NodeType::Group &&
        HasStructureModifier(static_cast<const Group*>(element)->elements)) {
      return true;
    }
  }
  return false;
}

struct ShapeGeometryFastPathRoute {
  bool hasFastPath = false;
  bool hasOtherContentAnimation = false;
  bool hasInsetStroke = false;
};

// A single animated Rectangle/Ellipse can keep its native primitive keyframes, but any sibling
// content animation, inset stroke or structure modifier keeps the compiled route.
static void InspectShapeGeometryFastPathRoute(const SVGAnimationWriter& writer,
                                              const std::vector<Element*>& elements,
                                              ShapeGeometryFastPathRoute* route) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
        if (writer.HasNativeShapeGeometryFastPath(element)) {
          route->hasFastPath = true;
        } else if (writer.BindingsFor(element) != nullptr) {
          route->hasOtherContentAnimation = true;
        }
        break;
      case NodeType::Stroke:
        if (StrokeAlignInset(static_cast<const Stroke*>(element)) != 0.0f) {
          route->hasInsetStroke = true;
        }
        if (writer.BindingsFor(element) != nullptr) {
          route->hasOtherContentAnimation = true;
        }
        break;
      case NodeType::Group:
      case NodeType::TextBox:
        if (writer.BindingsFor(element) != nullptr) {
          route->hasOtherContentAnimation = true;
        }
        if (element->nodeType() == NodeType::Group) {
          InspectShapeGeometryFastPathRoute(writer, static_cast<const Group*>(element)->elements,
                                            route);
        } else {
          InspectShapeGeometryFastPathRoute(writer, static_cast<const TextBox*>(element)->elements,
                                            route);
        }
        break;
      default:
        if (HasNodeAnimation(writer, element)) {
          route->hasOtherContentAnimation = true;
        }
        break;
    }
  }
}

static bool CanEmitPreparedPathElements(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      return false;
    }
    switch (element->nodeType()) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Polystar:
      case NodeType::TrimPath:
      case NodeType::RoundCorner:
      case NodeType::MergePath:
      case NodeType::Repeater:
      case NodeType::Path:
        break;
      case NodeType::Text:
        break;
      case NodeType::Group:
        if (!CanEmitPreparedPathElements(static_cast<const Group*>(element)->elements)) {
          return false;
        }
        break;
      case NodeType::TextBox:
        if (!static_cast<const TextBox*>(element)->elements.empty() &&
            !CanEmitPreparedPathElements(static_cast<const TextBox*>(element)->elements)) {
          return false;
        }
        break;
      case NodeType::Fill:
        if (!PreparedColorSourceUsable(static_cast<const Fill*>(element)->color)) {
          return false;
        }
        break;
      case NodeType::Stroke:
        if (!PreparedColorSourceUsable(static_cast<const Stroke*>(element)->color)) {
          return false;
        }
        break;
      default:
        return false;
    }
  }
  return true;
}

// Geometry must be authored directly on the layer: a Group owns its own transform, alpha and
// painter scoping, which the prepared leaves do not reproduce once the group is flattened.
static bool HasTopLevelPreparedGeometry(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Polystar:
      case NodeType::Text:
        return true;
      case NodeType::Group:
        if (HasTopLevelPreparedGeometry(static_cast<const Group*>(element)->elements)) {
          return true;
        }
        break;
      case NodeType::TextBox:
        if (HasTopLevelPreparedGeometry(static_cast<const TextBox*>(element)->elements)) {
          return true;
        }
        break;
      default:
        break;
    }
  }
  return false;
}

// A vertical box without justify keeps the prepared glyph placement; justified vertical columns

// A modifier-only TextBox contributes padding and writing-mode that the layout pass applies to the
// authored string; prepared glyphs do not carry them, so the prepared text emission applies both.
static void CollectModifierTextScopes(
    const std::vector<Element*>& elements, tgfx::Point offset, bool vertical,
    std::unordered_map<const Text*, SVGPreparedTextScope>* scopes) {
  const TextBox* modifier = FindModifierTextBox(elements);
  if (modifier != nullptr) {
    offset.x += modifier->padding.left;
    offset.y += modifier->padding.top;
    vertical = vertical || modifier->writingMode == WritingMode::Vertical;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Text:
        (*scopes)[static_cast<const Text*>(element)] = {offset, vertical};
        break;
      case NodeType::TextBox: {
        const auto* box = static_cast<const TextBox*>(element);
        if (!box->elements.empty()) {
          CollectModifierTextScopes(box->elements, offset,
                                    vertical || box->writingMode == WritingMode::Vertical, scopes);
        }
        break;
      }
      case NodeType::Group:
        CollectModifierTextScopes(static_cast<const Group*>(element)->elements, offset, vertical,
                                  scopes);
        break;
      default:
        break;
    }
  }
}

// Fidelity must consume the final shaped glyphs; only Native keeps the readable string, and only
// when the viewer can reproduce the layout. A Text without authored glyphRuns still has runtime

// Native text keeps the readable string and the run's enclosing transforms; prepared draws bake

// The compiled prepared pipeline covers only element types whose descriptor certifies prepared
// geometry or painter channels. Groups are containers, so their children are checked recursively.
static bool CanUseCompiledTracks(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      return false;
    }
    if (element->nodeType() == NodeType::Group) {
      if (!CanUseCompiledTracks(static_cast<const Group*>(element)->elements)) {
        return false;
      }
      continue;
    }
    if (!IsSVGPreparedTrackNode(element->nodeType())) {
      return false;
    }
  }
  return true;
}

bool SVGWriter::canEmitPreparedContents(const Layer* layer) const {
  if (layer == nullptr || layer->composition != nullptr || _doc == nullptr) {
    return false;
  }
  bool contentAnimated = HasContentAnimation(_animWriter, layer);
  if (!contentAnimated) {
    return preparedSnapshot(layer) != nullptr;
  }
  if (!CanEmitPreparedPathElements(layer->contents) ||
      !HasTopLevelPreparedGeometry(layer->contents)) {
    return false;
  }
  if (HasStructureModifier(layer->contents)) {
    // Trim / RoundCorner / Merge can rebake from the final prepared scope even when the compiled
    // numeric plan cannot enclose the contour.
    return true;
  }
  return CanHostPreparedAnimation(_animWriter, layer->contents);
}

// A fill and a stroke paint the same geometry as two elements, and text splits per line or run, so
// only a single non-text paint is guaranteed to become exactly one element.
bool SVGWriter::layerEmitsSingleElement(const Layer* layer) const {
  if (layer == nullptr || layer->composition != nullptr || !layer->children.empty() ||
      !canEmitPreparedContents(layer)) {
    return false;
  }
  const auto* snapshot = preparedSnapshot(layer);
  if (snapshot == nullptr || snapshot->draws.size() != 1) {
    return false;
  }
  const auto& op = snapshot->draws.front();
  return op.shape != nullptr && op.textBlob == nullptr && op.paints.size() == 1 &&
         op.copyProvenance.empty();
}

SVGPreparedEmitter& SVGWriter::ensurePreparedEmitter() {
  if (_preparedEmitter == nullptr) {
    _authoredSources.clear();
    if (_doc != nullptr) {
      for (const auto& node : _doc->nodes) {
        if (node != nullptr) {
          _authoredSources.insert(node.get());
        }
      }
    }
    _preparedEmitter = std::make_unique<SVGPreparedEmitter>(_defs, _exportOptions, _context->budget,
                                                            _context->initialFrame.get(), &_gpu,
                                                            _context->session.get(), _warnings);
    _preparedEmitter->setAuthoredSources(&_authoredSources);
    _preparedEmitter->setShapeAnimations(&_animWriter);
    _preparedEmitter->setModifierResolver(&_resolver);
    _preparedEmitter->setWoff2Fonts(&_context->woff2Fonts);
    _preparedEmitter->setIdPools(&_context->reservedIds, &_context->usedIds);
  }
  return *_preparedEmitter;
}

void SVGWriter::beginFoldedBodyTransform(const Matrix& matrix, const std::string& layerId) {
  auto& emitter = ensurePreparedEmitter();
  emitter.setBaseTransform(matrix);
  if (!layerId.empty()) {
    emitter.setFoldedLayerId(layerId);
  }
}

void SVGWriter::endFoldedBodyTransform() {
  auto& emitter = ensurePreparedEmitter();
  emitter.setBaseTransform(Matrix{});
  emitter.setFoldedLayerId({});
}

void SVGWriter::collectAnimatedTextModifiers(const std::vector<Element*>& elements,
                                             std::vector<const TextModifier*>* modifiers) const {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TextModifier) {
      static const char* names[] = {
          "alpha",   "anchor.x", "anchor.y", "position.x", "position.y",  "rotation",   "scale.x",
          "scale.y", "skew",     "skewAxis", "fillColor",  "strokeColor", "strokeWidth"};
      for (const auto* name : names) {
        if (_animWriter.FindBinding(element, name) != nullptr) {
          modifiers->push_back(static_cast<const TextModifier*>(element));
          break;
        }
      }
      continue;
    }
    if (element->nodeType() == NodeType::Group) {
      collectAnimatedTextModifiers(static_cast<const Group*>(element)->elements, modifiers);
    } else if (element->nodeType() == NodeType::TextBox) {
      const auto* box = static_cast<const TextBox*>(element);
      if (!box->elements.empty()) {
        collectAnimatedTextModifiers(box->elements, modifiers);
      }
    }
  }
}

void SVGWriter::collectAnimatedTextNodes(const std::vector<Element*>& elements,
                                         std::vector<const Text*>* texts) const {
  static const char* names[] = {"fontSize",  "letterSpacing", "text",      "fontFamily",
                                "fontStyle", "fauxBold",      "fauxItalic"};
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Text) {
      for (const auto* name : names) {
        if (_animWriter.FindBinding(element, name) != nullptr) {
          texts->push_back(static_cast<const Text*>(element));
          break;
        }
      }
      continue;
    }
    if (element->nodeType() == NodeType::Group) {
      collectAnimatedTextNodes(static_cast<const Group*>(element)->elements, texts);
    } else if (element->nodeType() == NodeType::TextBox) {
      const auto* box = static_cast<const TextBox*>(element);
      if (!box->elements.empty()) {
        collectAnimatedTextNodes(box->elements, texts);
      }
    }
  }
}

void SVGWriter::collectTextModifiers(const std::vector<Element*>& elements,
                                     std::vector<const TextModifier*>* modifiers) const {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TextModifier) {
      modifiers->push_back(static_cast<const TextModifier*>(element));
      continue;
    }
    if (element->nodeType() == NodeType::Group) {
      collectTextModifiers(static_cast<const Group*>(element)->elements, modifiers);
    } else if (element->nodeType() == NodeType::TextBox) {
      const auto* box = static_cast<const TextBox*>(element);
      if (!box->elements.empty()) {
        collectTextModifiers(box->elements, modifiers);
      }
    }
  }
}

// The RangeSelector channels that can drive the per-glyph selection factor over time.
static const char* TextSelectorChannelNames[] = {"start",  "end",     "offset",
                                                 "easeIn", "easeOut", "weight"};

void SVGWriter::collectAnimatedTextSelectors(const std::vector<Element*>& elements,
                                             std::vector<const RangeSelector*>* selectors) const {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TextModifier) {
      for (const auto* selector : static_cast<const TextModifier*>(element)->selectors) {
        if (selector == nullptr || selector->nodeType() != NodeType::RangeSelector) {
          continue;
        }
        for (const auto* name : TextSelectorChannelNames) {
          if (_animWriter.FindBinding(selector, name) != nullptr) {
            selectors->push_back(static_cast<const RangeSelector*>(selector));
            break;
          }
        }
      }
      continue;
    }
    if (element->nodeType() == NodeType::Group) {
      collectAnimatedTextSelectors(static_cast<const Group*>(element)->elements, selectors);
    } else if (element->nodeType() == NodeType::TextBox) {
      const auto* box = static_cast<const TextBox*>(element);
      if (!box->elements.empty()) {
        collectAnimatedTextSelectors(box->elements, selectors);
      }
    }
  }
}

// One animated RangeSelector channel that drives the per-glyph selection factor.
struct TextSelectorChannel {
  const Channel* channel = nullptr;
  double fallback = 0;
};

// One authored RangeSelector plus the tgfx copy the certificate mutates while probing.
struct TextSelectorDriver {
  std::shared_ptr<tgfx::RangeSelector> runtime = {};
  TextSelectorChannel start = {};
  TextSelectorChannel end = {};
  TextSelectorChannel offset = {};
  TextSelectorChannel easeIn = {};
  TextSelectorChannel easeOut = {};
  TextSelectorChannel weight = {};
};

struct TextFactorInterval {
  double low = 0;
  double high = 0;
};

static double EvaluateFloatChannelAt(const Channel* channel, double frame) {
  auto value = SVGTrackCompiler::Evaluate(channel, frame);
  auto* result = std::get_if<float>(&value);
  return result != nullptr ? static_cast<double>(*result) : 0.0;
}

// Maps a frame of the merged sampled window into one source animation's own content frames, the
// same mapping the runtime applies for offsets, looping and ping-pong.
static double SourceContentFrame(const SVGAnimationBinding* binding, double frameRate, double frame,
                                 bool leftLimit = true) {
  if (binding == nullptr || binding->animation == nullptr || !(frameRate > 0) ||
      !std::isfinite(frame)) {
    return frame;
  }
  auto clock = SVGTrackCompiler::Clock(*binding);
  double microseconds = frame / frameRate * 1000000.0;
  double content = 0;
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (!std::isfinite(microseconds) || microseconds < 0 || microseconds >= 0x1p63 ||
      !clock.resolve(&durationUs, &offsetUs)) {
    return frame;
  }
  // A frame on the period end belongs to the left limit of the final microsecond; rounding it up to
  // the exact duration would wrap it to the next period.
  int64_t us = static_cast<int64_t>(std::llround(microseconds));
  if (leftLimit && clock.loop != LoopMode::PingPong && durationUs > 0 && us >= durationUs) {
    // Loop wraps at the period end and Once holds its last value; both need the left limit of the
    // final microsecond. Ping-pong reaches its peak exactly at the period end, so it keeps it.
    us = durationUs - 1;
  }
  if (!clock.contentFrameAtUs(us, &content)) {
    return frame;
  }
  return content;
}

// Adds every source wrap inside the merged window as a certificate boundary, so no interval spans a
// loop or ping-pong seam where the content frame jumps.
static void AppendWrapFrames(const std::vector<const SVGAnimationBinding*>& bindings,
                             double duration, double frameRate, std::vector<double>* frames) {
  if (frames == nullptr || !(duration > 0) || !(frameRate > 0)) {
    return;
  }
  for (const auto* binding : bindings) {
    if (binding == nullptr || binding->animation == nullptr || !binding->playing ||
        binding->animation->loop == LoopMode::Once || binding->animation->frameRate <= 0) {
      continue;
    }
    double periodSeconds =
        static_cast<double>(binding->animation->duration) / binding->animation->frameRate;
    if (!(periodSeconds > 0)) {
      continue;
    }
    double offsetSeconds = static_cast<double>(binding->offsetUs) / 1000000.0;
    double phase = std::fmod(offsetSeconds, periodSeconds);
    if (phase < 0) {
      phase += periodSeconds;
    }
    double first = phase > 0 ? periodSeconds - phase : periodSeconds;
    for (double seconds = first; seconds * frameRate < duration; seconds += periodSeconds) {
      frames->push_back(seconds * frameRate);
    }
  }
}

// Encloses a scalar channel over [start, end] from its endpoint values plus the track compiler's
// linear residual. The residual covers Bezier easing without inheriting the full keyframe segment.
static bool TextChannelEnclosure(const Channel* channel, double fallback, double start, double end,
                                 TextFactorInterval* range) {
  if (channel == nullptr) {
    *range = {fallback, fallback};
    return true;
  }
  auto residual = SVGTrackCompiler::LinearResidual(channel, start, end, 0);
  if (!std::isfinite(residual)) {
    return false;
  }
  auto startValue = EvaluateFloatChannelAt(channel, start);
  auto endValue = EvaluateFloatChannelAt(channel, end);
  if (!std::isfinite(startValue) || !std::isfinite(endValue)) {
    return false;
  }
  auto margin = 2 * std::fabs(residual);
  *range = {std::min(startValue, endValue) - margin, std::max(startValue, endValue) + margin};
  return true;
}

static TextFactorInterval AddFactorInterval(const TextFactorInterval& first,
                                            const TextFactorInterval& second) {
  return {first.low + second.low, first.high + second.high};
}

static TextFactorInterval MultiplyFactorInterval(const TextFactorInterval& first,
                                                 const TextFactorInterval& second) {
  std::array<double, 4> products = {first.low * second.low, first.low * second.high,
                                    first.high * second.low, first.high * second.high};
  return {*std::min_element(products.begin(), products.end()),
          *std::max_element(products.begin(), products.end())};
}

// Interval form of tgfx's OverlayFactor: every selector mode is monotone in both operands except
// Subtract, which branches on the sign of the incoming factor.
static TextFactorInterval OverlayFactorInterval(const TextFactorInterval& base,
                                                const TextFactorInterval& factor,
                                                tgfx::SelectorMode mode) {
  switch (mode) {
    case tgfx::SelectorMode::Add:
      return AddFactorInterval(base, factor);
    case tgfx::SelectorMode::Subtract: {
      TextFactorInterval positive =
          MultiplyFactorInterval(base, {1.0 - factor.high, 1.0 - factor.low});
      TextFactorInterval negative =
          MultiplyFactorInterval(base, {-1.0 - factor.high, -1.0 - factor.low});
      return {std::min(positive.low, negative.low), std::max(positive.high, negative.high)};
    }
    case tgfx::SelectorMode::Intersect:
      return MultiplyFactorInterval(base, factor);
    case tgfx::SelectorMode::Min:
      return {std::min(base.low, factor.low), std::min(base.high, factor.high)};
    case tgfx::SelectorMode::Max:
      return {std::max(base.low, factor.low), std::max(base.high, factor.high)};
    case tgfx::SelectorMode::Difference: {
      auto maximum = std::max(std::fabs(base.low - factor.high), std::fabs(base.high - factor.low));
      auto overlaps = base.low <= factor.high && factor.low <= base.high;
      auto minimum =
          overlaps ? 0.0
                   : std::min(std::fabs(base.low - factor.high), std::fabs(factor.low - base.high));
      return {minimum, maximum};
    }
    default:
      return factor;
  }
}

/**
 * Exact per-glyph selection factors of one TextModifier, plus an interval enclosure over a frame
 * range. Values reuse tgfx's own range shaping and mode combination; the enclosure probes the
 * extremal range placements a shape can reach, so it never replaces the source math with a copy.
 */
class TextSelectorFactors {
 public:
  TextSelectorFactors() = default;

  TextSelectorFactors(const std::vector<TextSelector*>& selectors, size_t count,
                      const SVGAnimationWriter& writer)
      : _count(count) {
    for (auto* selector : selectors) {
      if (selector == nullptr || selector->nodeType() != NodeType::RangeSelector) {
        continue;
      }
      auto* range = static_cast<const RangeSelector*>(selector);
      auto converted = ToTGFXTextSelector(range);
      if (converted == nullptr) {
        continue;
      }
      TextSelectorDriver driver = {};
      driver.runtime = std::static_pointer_cast<tgfx::RangeSelector>(converted);
      driver.start = MakeChannel(writer, range, "start", range->start);
      driver.end = MakeChannel(writer, range, "end", range->end);
      driver.offset = MakeChannel(writer, range, "offset", range->offset);
      driver.easeIn = MakeChannel(writer, range, "easeIn", range->easeIn);
      driver.easeOut = MakeChannel(writer, range, "easeOut", range->easeOut);
      driver.weight = MakeChannel(writer, range, "weight", range->weight);
      _animated = _animated || driver.start.channel != nullptr || driver.end.channel != nullptr ||
                  driver.offset.channel != nullptr || driver.easeIn.channel != nullptr ||
                  driver.easeOut.channel != nullptr || driver.weight.channel != nullptr;
      _runtime.push_back(std::move(converted));
      _drivers.push_back(std::move(driver));
    }
  }

  /** Returns true when at least one selector channel is driven by an animation. */
  bool animated() const {
    return _animated;
  }

  /** Returns the exact combined factor of `glyph` at `frame`. */
  double value(size_t glyph, double frame) const {
    if (_runtime.empty()) {
      return 1.0;
    }
    for (const auto& driver : _drivers) {
      ApplyChannels(driver, frame);
    }
    return tgfx::TextSelector::CalculateCombinedFactor(_runtime, glyph, _count);
  }

  /**
   * Encloses the combined factor of `glyph` over [start, end]. Returns false when the selector
   * cannot be bounded: animated easing on the triangle shape and shuffled order both break the
   * placement envelope, so those keep the sampled path.
   */
  bool range(size_t glyph, double start, double end, TextFactorInterval* result) const {
    if (_runtime.empty()) {
      *result = {1.0, 1.0};
      return true;
    }
    TextFactorInterval total = {};
    bool first = true;
    for (const auto& driver : _drivers) {
      TextFactorInterval factor = {};
      if (!SelectorRange(driver, glyph, start, end, &factor)) {
        return false;
      }
      if (first && driver.runtime->mode() != tgfx::SelectorMode::Subtract) {
        total = factor;
      } else {
        total = OverlayFactorInterval(total, factor, driver.runtime->mode());
      }
      first = false;
    }
    *result = {std::clamp(total.low, -1.0, 1.0), std::clamp(total.high, -1.0, 1.0)};
    return true;
  }

 private:
  static TextSelectorChannel MakeChannel(const SVGAnimationWriter& writer,
                                         const RangeSelector* node, const char* name,
                                         float fallback) {
    TextSelectorChannel channel = {};
    channel.fallback = fallback;
    auto* binding = writer.FindBinding(node, name);
    if (binding != nullptr) {
      channel.channel = binding->channel;
    }
    return channel;
  }

  // Writes the channel values of `frame` into the tgfx copy. The copy is private to this object,
  // which is what lets the const probes above work without touching the exported document.
  void ApplyChannels(const TextSelectorDriver& driver, double frame) const {
    auto* runtime = driver.runtime.get();
    runtime->setStart(static_cast<float>(TextSelectorChannelValue(driver.start, frame)));
    runtime->setEnd(static_cast<float>(TextSelectorChannelValue(driver.end, frame)));
    runtime->setOffset(static_cast<float>(TextSelectorChannelValue(driver.offset, frame)));
    runtime->setEaseIn(static_cast<float>(TextSelectorChannelValue(driver.easeIn, frame)));
    runtime->setEaseOut(static_cast<float>(TextSelectorChannelValue(driver.easeOut, frame)));
    runtime->setWeight(static_cast<float>(TextSelectorChannelValue(driver.weight, frame)));
  }

  static double TextSelectorChannelValue(const TextSelectorChannel& source, double frame) {
    if (source.channel == nullptr) {
      return source.fallback;
    }
    return EvaluateFloatChannelAt(source.channel, frame);
  }

  bool SelectorRange(const TextSelectorDriver& driver, size_t glyph, double start, double end,
                     TextFactorInterval* result) const {
    auto* runtime = driver.runtime.get();
    if (runtime->randomOrder()) {
      return false;
    }
    if (runtime->shape() == tgfx::SelectorShape::Triangle &&
        (driver.easeIn.channel != nullptr || driver.easeOut.channel != nullptr)) {
      return false;
    }
    TextFactorInterval startRange, endRange, offsetRange, easeInRange, easeOutRange, weightRange;
    if (!TextChannelEnclosure(driver.start.channel, driver.start.fallback, start, end,
                              &startRange) ||
        !TextChannelEnclosure(driver.end.channel, driver.end.fallback, start, end, &endRange) ||
        !TextChannelEnclosure(driver.offset.channel, driver.offset.fallback, start, end,
                              &offsetRange) ||
        !TextChannelEnclosure(driver.easeIn.channel, driver.easeIn.fallback, start, end,
                              &easeInRange) ||
        !TextChannelEnclosure(driver.easeOut.channel, driver.easeOut.fallback, start, end,
                              &easeOutRange) ||
        !TextChannelEnclosure(driver.weight.channel, driver.weight.fallback, start, end,
                              &weightRange)) {
      return false;
    }
    auto scale = runtime->unit() == tgfx::SelectorUnit::Index ? static_cast<double>(_count) : 1.0;
    if (scale <= 0) {
      return false;
    }
    auto lowLow = std::min(startRange.low, startRange.high) / scale + offsetRange.low;
    auto lowHigh = std::max(startRange.low, startRange.high) / scale + offsetRange.high;
    auto highLow = std::min(endRange.low, endRange.high) / scale + offsetRange.low;
    auto highHigh = std::max(endRange.low, endRange.high) / scale + offsetRange.high;
    auto center = (static_cast<double>(glyph) + 0.5) / static_cast<double>(_count);
    // Every probe is an endpoint pair the range can actually reach, so the enclosure tightens as
    // the frame interval shrinks instead of inheriting the whole keyframe span.
    const double placements[4][2] = {{lowLow, highHigh},
                                     {lowHigh, highLow},
                                     {lowLow, highLow},
                                     {lowHigh, highHigh}};
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    for (const auto& placement : placements) {
      auto* range = driver.runtime.get();
      range->setStart(static_cast<float>(std::min(placement[0], placement[1]) * scale));
      range->setEnd(static_cast<float>(std::max(placement[0], placement[1]) * scale));
      range->setOffset(0);
      range->setEaseIn(static_cast<float>(easeInRange.low));
      range->setEaseOut(static_cast<float>(easeOutRange.low));
      range->setWeight(1);
      auto factor = static_cast<double>(range->calculateFactor(glyph, _count));
      lowest = std::min(lowest, factor);
      highest = std::max(highest, factor);
    }
    // The centred shapes peak at 1 when the glyph centre lies inside the reachable range centre,
    // and every shape drops to 0 when the range can miss the glyph span entirely.
    auto centerLow = (lowLow + highLow) * 0.5;
    auto centerHigh = (lowHigh + highHigh) * 0.5;
    auto glyphStart = static_cast<double>(glyph) / static_cast<double>(_count);
    auto glyphEnd = static_cast<double>(glyph + 1) / static_cast<double>(_count);
    if (centerLow <= center && center <= centerHigh) {
      highest = std::max(highest, 1.0);
    }
    if (highLow <= glyphStart || lowLow >= glyphEnd) {
      lowest = std::min(lowest, 0.0);
    }
    *result = MultiplyFactorInterval({lowest, highest}, weightRange);
    return std::isfinite(result->low) && std::isfinite(result->high);
  }

  std::vector<TextSelectorDriver> _drivers = {};
  std::vector<std::shared_ptr<tgfx::TextSelector>> _runtime = {};
  size_t _count = 0;
  bool _animated = false;
};

// One animated TextModifier alpha channel and the selector factors of every glyph. The runtime
// multiplies max(0, (alpha - 1) * abs(factor) + 1) into every glyph the modifier reaches.
struct TextAlphaFactor {
  const Channel* channel = nullptr;
  double fallback = 1.0;
  const SVGAnimationBinding* binding = nullptr;
  double mergedFrameRate = 0;
  TextSelectorFactors factors = {};
};

static double TextAlphaFactorValue(const TextAlphaFactor& source, double frame) {
  if (source.channel == nullptr) {
    return source.fallback;
  }
  return EvaluateFloatChannelAt(source.channel,
                                SourceContentFrame(source.binding, source.mergedFrameRate, frame));
}

// Per-glyph alpha model: a t=0 base alpha times the product of the animated modifier factors.
struct TextAlphaLeafModel {
  std::vector<const TextAlphaFactor*> sources = {};
  size_t glyph = 0;
  double baseAlpha = 0;
};

struct TextAlphaSegment {
  double startFrame = 0;
  double endFrame = 0;
  double startValue = 0;
  double endValue = 0;
};

static double TextAlphaProductValue(const TextAlphaLeafModel& model, double frame) {
  double product = 1.0;
  for (const auto* source : model.sources) {
    auto factor = std::fabs(source->factors.value(model.glyph, frame));
    product *= std::max(0.0, (TextAlphaFactorValue(*source, frame) - 1.0) * factor + 1.0);
  }
  return product;
}

static bool TextAlphaChannelEnclosure(const TextAlphaFactor& source, double start, double end,
                                      TextFactorInterval* range) {
  double contentStart = SourceContentFrame(source.binding, source.mergedFrameRate, start);
  double contentEnd =
      SourceContentFrame(source.binding, source.mergedFrameRate, std::nextafter(end, start));
  if (contentEnd < contentStart && source.binding != nullptr &&
      source.binding->animation != nullptr) {
    contentStart = 0;
    contentEnd = static_cast<double>(source.binding->animation->duration);
  }
  return TextChannelEnclosure(source.channel, source.fallback, contentStart, contentEnd, range);
}

static bool TextAlphaProductRange(const TextAlphaLeafModel& model, double start, double end,
                                  double* low, double* high) {
  double lowProduct = 1.0;
  double highProduct = 1.0;
  for (const auto* source : model.sources) {
    TextFactorInterval channel = {};
    if (!TextAlphaChannelEnclosure(*source, start, end, &channel)) {
      return false;
    }
    TextFactorInterval factor = {};
    if (!source->factors.range(model.glyph, start, end, &factor)) {
      return false;
    }
    auto lowFactor = std::numeric_limits<double>::infinity();
    auto highFactor = -std::numeric_limits<double>::infinity();
    const double alphas[2] = {channel.low, channel.high};
    const double factors[2] = {std::fabs(factor.low), std::fabs(factor.high)};
    for (double alpha : alphas) {
      for (double value : factors) {
        auto contribution = std::max(0.0, (alpha - 1.0) * value + 1.0);
        lowFactor = std::min(lowFactor, contribution);
        highFactor = std::max(highFactor, contribution);
      }
    }
    lowProduct *= lowFactor;
    highProduct *= highFactor;
  }
  *low = lowProduct;
  *high = highProduct;
  return std::isfinite(lowProduct) && std::isfinite(highProduct);
}

static bool CompileTextAlphaInterval(const TextAlphaLeafModel& model, double start, double end,
                                     size_t depth, SVGTrackBudget* budget,
                                     std::vector<TextAlphaSegment>* segments);

static bool CompileTextAlphaLeaf(const TextAlphaLeafModel& model, const std::vector<double>& frames,
                                 SVGTrackBudget* budget, std::vector<TextAlphaSegment>* segments) {
  segments->clear();
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    if (!CompileTextAlphaInterval(model, frames[i], frames[i + 1], 0, budget, segments)) {
      return false;
    }
  }
  return !segments->empty();
}

static bool CompileTextAlphaInterval(const TextAlphaLeafModel& model, double start, double end,
                                     size_t depth, SVGTrackBudget* budget,
                                     std::vector<TextAlphaSegment>* segments) {
  constexpr double Infinity = std::numeric_limits<double>::infinity();
  // The channels are floats, so probe past the float-resolution edge like other track compilers.
  constexpr double EndpointMargin = 1e-4;
  double startProbe = start;
  double endProbe = end;
  if (end - start > EndpointMargin * 3) {
    startProbe += EndpointMargin;
    endProbe -= EndpointMargin;
  } else {
    startProbe = endProbe = start + (end - start) / 2;
  }
  TextAlphaSegment segment = {};
  segment.startFrame = start;
  segment.endFrame = end;
  segment.startValue = model.baseAlpha * TextAlphaProductValue(model, startProbe);
  segment.endValue = model.baseAlpha * TextAlphaProductValue(model, endProbe);
  if (!std::isfinite(segment.startValue) || !std::isfinite(segment.endValue)) {
    budget->reject("text alpha track must stay finite");
    return false;
  }
  auto openStart = std::nextafter(start, end);
  auto openEnd = std::nextafter(end, start);
  double low = 1.0;
  double high = 1.0;
  auto bound = Infinity;
  if (openEnd > openStart && TextAlphaProductRange(model, openStart, openEnd, &low, &high)) {
    low *= model.baseAlpha;
    high *= model.baseAlpha;
    auto chordLow = std::min(segment.startValue, segment.endValue);
    auto chordHigh = std::max(segment.startValue, segment.endValue);
    auto residual = std::max({0.0, low - chordHigh, chordLow - high});
    // A selector sweep can bow inside an enclosure whose endpoints already match the chord, so the
    // midpoint is compared against the value the animation actually interpolates.
    auto middle = model.baseAlpha * TextAlphaProductValue(model, start + (end - start) / 2);
    residual =
        std::max(residual, std::fabs(middle - (segment.startValue + segment.endValue) * 0.5));
    bound = std::nextafter(residual + 8 * std::numeric_limits<float>::epsilon() *
                                          std::max({std::fabs(low), std::fabs(high)}),
                           Infinity);
  }
  if (bound <= budget->alphaTolerance) {
    size_t existing = segments->empty() ? 0 : segments->size() + 1;
    if (!budget->reserve(segments->empty() ? 2 : 1, existing)) {
      return false;
    }
    segments->push_back(segment);
    return true;
  }
  double middle = start + (end - start) / 2;
  if (depth >= budget->maxDepth || middle <= start || middle >= end) {
    budget->reject("text alpha certificate exceeded its subdivision budget");
    return false;
  }
  return CompileTextAlphaInterval(model, start, middle, depth + 1, budget, segments) &&
         CompileTextAlphaInterval(model, middle, end, depth + 1, budget, segments);
}

bool SVGWriter::hasTextAnimation(const Layer* layer) const {
  if (layer == nullptr || _animWriter.plan() == nullptr) {
    return false;
  }
  std::vector<const TextModifier*> modifiers = {};
  collectAnimatedTextModifiers(layer->contents, &modifiers);
  std::vector<const RangeSelector*> selectors = {};
  collectAnimatedTextSelectors(layer->contents, &selectors);
  std::vector<const Text*> texts = {};
  collectAnimatedTextNodes(layer->contents, &texts);
  return !modifiers.empty() || !selectors.empty() || !texts.empty();
}

// Exact per-glyph text modifier transform: the runtime applies
// T(position*f) * T(pivot) * R(rotation*f) * R(-axis) * K(-skew*f) * R(axis) * S(scale) * T(-pivot)
// before the layout matrix, with pivot = glyph anchor + modifier anchor * f.
struct TextTransformChannel {
  const Channel* channel = nullptr;
  double fallback = 0;
  const SVGAnimationBinding* binding = nullptr;
  double mergedFrameRate = 0;
};

struct TextTransformModifier {
  const TextModifier* modifier = nullptr;
  TextSelectorFactors factors = {};
  TextTransformChannel anchorX = {};
  TextTransformChannel anchorY = {};
  TextTransformChannel positionX = {};
  TextTransformChannel positionY = {};
  TextTransformChannel rotation = {};
  TextTransformChannel scaleX = {};
  TextTransformChannel scaleY = {};
  TextTransformChannel skew = {};
  TextTransformChannel skewAxis = {};
};

struct TextInterval {
  double low = 0;
  double high = 0;
};

struct TextAffineInterval {
  TextInterval a = {1, 1};
  TextInterval b = {0, 0};
  TextInterval c = {0, 0};
  TextInterval d = {1, 1};
  TextInterval tx = {0, 0};
  TextInterval ty = {0, 0};
};

static TextInterval AddTextInterval(const TextInterval& first, const TextInterval& second) {
  return {first.low + second.low, first.high + second.high};
}

static TextInterval MultiplyTextInterval(const TextInterval& first, const TextInterval& second) {
  std::array<double, 4> products = {first.low * second.low, first.low * second.high,
                                    first.high * second.low, first.high * second.high};
  return {*std::min_element(products.begin(), products.end()),
          *std::max_element(products.begin(), products.end())};
}

static TextInterval ScaleTextInterval(const TextInterval& value, double factor) {
  return MultiplyTextInterval(value, {factor, factor});
}

static double TextTransformChannelValue(const TextTransformChannel& source, double frame,
                                        bool leftLimit = true) {
  if (source.channel == nullptr) {
    return source.fallback;
  }
  return EvaluateFloatChannelAt(
      source.channel, SourceContentFrame(source.binding, source.mergedFrameRate, frame, leftLimit));
}

static bool TextTransformChannelRange(const TextTransformChannel& source, double start, double end,
                                      TextInterval* range) {
  double contentStart = SourceContentFrame(source.binding, source.mergedFrameRate, start);
  // The right endpoint uses its left limit: an interval that ends exactly on a seam still belongs
  // to the current period, while a seam strictly inside the interval is a real wrap.
  double contentEnd =
      SourceContentFrame(source.binding, source.mergedFrameRate, std::nextafter(end, start));
  if (contentEnd < contentStart && source.binding != nullptr &&
      source.binding->animation != nullptr) {
    contentStart = 0;
    contentEnd = static_cast<double>(source.binding->animation->duration);
  }
  TextFactorInterval enclosure = {};
  if (!TextChannelEnclosure(source.channel, source.fallback, contentStart, contentEnd,
                            &enclosure)) {
    return false;
  }
  *range = {enclosure.low, enclosure.high};
  return true;
}

static void IncludeTextAngle(TextInterval* range, double value) {
  range->low = std::min(range->low, value);
  range->high = std::max(range->high, value);
}

static bool TextSinCosRange(double start, double end, TextInterval* sine, TextInterval* cosine) {
  constexpr double TwoPi = 6.28318530717958647692;
  if (!std::isfinite(start) || !std::isfinite(end) || end < start) {
    return false;
  }
  if (end - start >= TwoPi) {
    *sine = {-1, 1};
    *cosine = {-1, 1};
    return true;
  }
  *sine = {std::min(std::sin(start), std::sin(end)), std::max(std::sin(start), std::sin(end))};
  *cosine = {std::min(std::cos(start), std::cos(end)), std::max(std::cos(start), std::cos(end))};
  constexpr double HalfPi = 1.57079632679489661923;
  auto first = static_cast<long long>(std::ceil((start - HalfPi) / HalfPi));
  auto last = static_cast<long long>(std::floor((end - HalfPi) / HalfPi));
  for (auto index = first; index <= last; ++index) {
    auto angle = HalfPi + static_cast<double>(index) * HalfPi;
    if (angle <= start || angle >= end) {
      continue;
    }
    auto quadrant = ((index % 4) + 4) % 4;
    if (quadrant == 0) {
      IncludeTextAngle(sine, 1);
    } else if (quadrant == 1) {
      IncludeTextAngle(cosine, -1);
    } else if (quadrant == 2) {
      IncludeTextAngle(sine, -1);
    } else {
      IncludeTextAngle(cosine, 1);
    }
  }
  return true;
}

static bool TextTanRange(double start, double end, TextInterval* tangent) {
  constexpr double Pi = 3.14159265358979323846;
  constexpr double HalfPi = 1.57079632679489661923;
  if (!std::isfinite(start) || !std::isfinite(end) || end < start || end - start >= Pi) {
    return false;
  }
  auto first = static_cast<long long>(std::ceil((start - HalfPi) / Pi));
  auto last = static_cast<long long>(std::floor((end - HalfPi) / Pi));
  for (auto index = first; index <= last; ++index) {
    auto pole = HalfPi + static_cast<double>(index) * Pi;
    if (pole >= start && pole <= end) {
      return false;
    }
  }
  *tangent = {std::min(std::tan(start), std::tan(end)), std::max(std::tan(start), std::tan(end))};
  return true;
}

static TextAffineInterval MultiplyTextAffine(const TextAffineInterval& left,
                                             const TextAffineInterval& right) {
  TextAffineInterval result = {};
  result.a =
      AddTextInterval(MultiplyTextInterval(left.a, right.a), MultiplyTextInterval(left.c, right.b));
  result.b =
      AddTextInterval(MultiplyTextInterval(left.b, right.a), MultiplyTextInterval(left.d, right.b));
  result.c =
      AddTextInterval(MultiplyTextInterval(left.a, right.c), MultiplyTextInterval(left.c, right.d));
  result.d =
      AddTextInterval(MultiplyTextInterval(left.b, right.c), MultiplyTextInterval(left.d, right.d));
  result.tx = AddTextInterval(AddTextInterval(MultiplyTextInterval(left.a, right.tx),
                                              MultiplyTextInterval(left.c, right.ty)),
                              left.tx);
  result.ty = AddTextInterval(AddTextInterval(MultiplyTextInterval(left.b, right.tx),
                                              MultiplyTextInterval(left.d, right.ty)),
                              left.ty);
  return result;
}

static void ApplyTextSkew(tgfx::Matrix* matrix, double skew, double skewAxis) {
  if (skew == 0.0 && skewAxis == 0.0) {
    return;
  }
  auto u = std::cos(skewAxis);
  auto v = std::sin(skewAxis);
  tgfx::Matrix temp = {};
  temp.setAll(u, -v, 0, v, u, 0);
  matrix->postConcat(temp);
  auto w = std::tan(skew);
  temp.setAll(1, w, 0, 0, 1, 0);
  matrix->postConcat(temp);
  temp.setAll(u, v, 0, -v, u, 0);
  matrix->postConcat(temp);
}

static tgfx::Matrix TextModifierMatrixAt(const TextTransformModifier& source, size_t glyph,
                                         const tgfx::Point& glyphAnchor, double frame,
                                         bool leftLimit = true) {
  auto factor = source.factors.value(glyph, frame);
  auto anchorX = TextTransformChannelValue(source.anchorX, frame, leftLimit);
  auto anchorY = TextTransformChannelValue(source.anchorY, frame, leftLimit);
  auto positionX = TextTransformChannelValue(source.positionX, frame, leftLimit);
  auto positionY = TextTransformChannelValue(source.positionY, frame, leftLimit);
  auto rotation = TextTransformChannelValue(source.rotation, frame, leftLimit);
  auto scaleX = TextTransformChannelValue(source.scaleX, frame, leftLimit);
  auto scaleY = TextTransformChannelValue(source.scaleY, frame, leftLimit);
  auto skew = TextTransformChannelValue(source.skew, frame, leftLimit);
  auto skewAxis = TextTransformChannelValue(source.skewAxis, frame, leftLimit);
  auto pivotX = static_cast<double>(glyphAnchor.x) + anchorX * factor;
  auto pivotY = static_cast<double>(glyphAnchor.y) + anchorY * factor;
  tgfx::Matrix transform = tgfx::Matrix::I();
  transform.postTranslate(static_cast<float>(-pivotX), static_cast<float>(-pivotY));
  transform.postScale(static_cast<float>((scaleX - 1.0) * factor + 1.0),
                      static_cast<float>((scaleY - 1.0) * factor + 1.0));
  ApplyTextSkew(&transform, -skew * factor * 3.14159265358979323846 / 180.0,
                skewAxis * 3.14159265358979323846 / 180.0);
  transform.postRotate(static_cast<float>(rotation * factor));
  transform.postTranslate(static_cast<float>(pivotX), static_cast<float>(pivotY));
  transform.postTranslate(static_cast<float>(positionX * factor),
                          static_cast<float>(positionY * factor));
  return transform;
}

static bool TextModifierRangeAt(const TextTransformModifier& source, size_t glyph,
                                const tgfx::Point& glyphAnchor, double start, double end,
                                TextAffineInterval* range) {
  TextInterval anchorX, anchorY, positionX, positionY, rotation, scaleX, scaleY, skew, skewAxis;
  if (!TextTransformChannelRange(source.anchorX, start, end, &anchorX) ||
      !TextTransformChannelRange(source.anchorY, start, end, &anchorY) ||
      !TextTransformChannelRange(source.positionX, start, end, &positionX) ||
      !TextTransformChannelRange(source.positionY, start, end, &positionY) ||
      !TextTransformChannelRange(source.rotation, start, end, &rotation) ||
      !TextTransformChannelRange(source.scaleX, start, end, &scaleX) ||
      !TextTransformChannelRange(source.scaleY, start, end, &scaleY) ||
      !TextTransformChannelRange(source.skew, start, end, &skew) ||
      !TextTransformChannelRange(source.skewAxis, start, end, &skewAxis)) {
    return false;
  }
  TextFactorInterval factorRange = {};
  if (!source.factors.range(glyph, start, end, &factorRange)) {
    return false;
  }
  TextInterval factor = {factorRange.low, factorRange.high};
  auto pivotX =
      AddTextInterval({glyphAnchor.x, glyphAnchor.x}, MultiplyTextInterval(anchorX, factor));
  auto pivotY =
      AddTextInterval({glyphAnchor.y, glyphAnchor.y}, MultiplyTextInterval(anchorY, factor));
  auto radians = 3.14159265358979323846 / 180.0;
  auto rotationRadians = MultiplyTextInterval(rotation, ScaleTextInterval(factor, radians));
  TextInterval sine, cosine;
  if (!TextSinCosRange(rotationRadians.low, rotationRadians.high, &sine, &cosine)) {
    return false;
  }
  auto axisRadians = ScaleTextInterval(skewAxis, radians);
  TextInterval axisSine, axisCosine;
  if (!TextSinCosRange(axisRadians.low, axisRadians.high, &axisSine, &axisCosine)) {
    return false;
  }
  auto skewRadians =
      MultiplyTextInterval(skew, ScaleTextInterval({-factor.high, -factor.low}, radians));
  TextInterval tangent;
  if (!TextTanRange(skewRadians.low, skewRadians.high, &tangent)) {
    return false;
  }
  TextAffineInterval result = {};
  result.tx = {-pivotX.high, -pivotX.low};
  result.ty = {-pivotY.high, -pivotY.low};
  TextAffineInterval scale = {};
  // Written as 1 + (scale - 1) * factor so an unanimated scale of 1 cannot widen through the
  // correlated factor terms.
  TextInterval scaleDeltaX = {scaleX.low - 1.0, scaleX.high - 1.0};
  TextInterval scaleDeltaY = {scaleY.low - 1.0, scaleY.high - 1.0};
  scale.a = AddTextInterval(MultiplyTextInterval(scaleDeltaX, factor), {1.0, 1.0});
  scale.d = AddTextInterval(MultiplyTextInterval(scaleDeltaY, factor), {1.0, 1.0});
  result = MultiplyTextAffine(scale, result);
  TextAffineInterval rotateAxis = {};
  rotateAxis.a = axisCosine;
  rotateAxis.b = axisSine;
  rotateAxis.c = {-axisSine.high, -axisSine.low};
  rotateAxis.d = axisCosine;
  result = MultiplyTextAffine(rotateAxis, result);
  TextAffineInterval shear = {};
  shear.c = tangent;
  result = MultiplyTextAffine(shear, result);
  TextAffineInterval inverseAxis = {};
  inverseAxis.a = axisCosine;
  inverseAxis.b = {-axisSine.high, -axisSine.low};
  inverseAxis.c = axisSine;
  inverseAxis.d = axisCosine;
  result = MultiplyTextAffine(inverseAxis, result);
  TextAffineInterval rotate = {};
  rotate.a = cosine;
  rotate.b = sine;
  rotate.c = {-sine.high, -sine.low};
  rotate.d = cosine;
  result = MultiplyTextAffine(rotate, result);
  TextAffineInterval pivot = {};
  pivot.tx = pivotX;
  pivot.ty = pivotY;
  result = MultiplyTextAffine(pivot, result);
  TextAffineInterval position = {};
  position.tx = MultiplyTextInterval(positionX, factor);
  position.ty = MultiplyTextInterval(positionY, factor);
  result = MultiplyTextAffine(position, result);
  *range = result;
  return true;
}

struct TextTransformSegment {
  double startFrame = 0;
  double endFrame = 0;
  tgfx::Matrix matrix = tgfx::Matrix::I();
};

static TextAffineInterval PointTextAffine(const tgfx::Matrix& matrix) {
  TextAffineInterval result = {};
  result.a = {matrix.getScaleX(), matrix.getScaleX()};
  result.b = {matrix.getSkewY(), matrix.getSkewY()};
  result.c = {matrix.getSkewX(), matrix.getSkewX()};
  result.d = {matrix.getScaleY(), matrix.getScaleY()};
  result.tx = {matrix.getTranslateX(), matrix.getTranslateX()};
  result.ty = {matrix.getTranslateY(), matrix.getTranslateY()};
  return result;
}

static tgfx::Matrix TextTransformValueAt(const std::vector<TextTransformModifier>& modifiers,
                                         size_t glyph, const tgfx::Point& anchor,
                                         const tgfx::Matrix& left, double frame,
                                         bool leftLimit = true) {
  tgfx::Matrix result = left;
  for (const auto& modifier : modifiers) {
    result.preConcat(TextModifierMatrixAt(modifier, glyph, anchor, frame, leftLimit));
  }
  return result;
}

static bool TextTransformRangeAt(const std::vector<TextTransformModifier>& modifiers, size_t glyph,
                                 const tgfx::Point& anchor, const tgfx::Matrix& left, double start,
                                 double end, TextAffineInterval* range) {
  TextAffineInterval result = PointTextAffine(left);
  for (const auto& modifier : modifiers) {
    TextAffineInterval local = {};
    if (!TextModifierRangeAt(modifier, glyph, anchor, start, end, &local)) {
      return false;
    }
    result = MultiplyTextAffine(result, local);
  }
  *range = result;
  return true;
}

// SMIL interpolates the six matrix components independently, so the deviation that matters is the
// gap between the enclosed component range and the straight line through the two endpoint values.
static double TextIntervalChordGap(const TextInterval& range, double startValue, double endValue) {
  auto chordLow = std::min(startValue, endValue);
  auto chordHigh = std::max(startValue, endValue);
  return std::max({0.0, chordLow - range.low, range.high - chordHigh});
}

static void TextMatrixMidpointGap(const tgfx::Matrix& start, const tgfx::Matrix& end,
                                  const tgfx::Matrix& middle, double* linearGap,
                                  double* translateGap) {
  auto gapX = std::fabs(middle.getScaleX() - (start.getScaleX() + end.getScaleX()) * 0.5f);
  auto gapY = std::fabs(middle.getSkewY() - (start.getSkewY() + end.getSkewY()) * 0.5f);
  auto gapU = std::fabs(middle.getSkewX() - (start.getSkewX() + end.getSkewX()) * 0.5f);
  auto gapV = std::fabs(middle.getScaleY() - (start.getScaleY() + end.getScaleY()) * 0.5f);
  auto gapTx =
      std::fabs(middle.getTranslateX() - (start.getTranslateX() + end.getTranslateX()) * 0.5f);
  auto gapTy =
      std::fabs(middle.getTranslateY() - (start.getTranslateY() + end.getTranslateY()) * 0.5f);
  *linearGap = std::max({gapX, gapY, gapU, gapV});
  *translateGap = std::max(gapTx, gapTy);
}

static bool CompileTextTransformInterval(const std::vector<TextTransformModifier>& modifiers,
                                         size_t glyph, const tgfx::Point& anchor,
                                         const tgfx::Matrix& left, double start, double end,
                                         size_t depth, double linearTolerance,
                                         double translateTolerance, SVGTrackBudget* budget,
                                         std::vector<TextTransformSegment>* segments) {
  TextTransformSegment segment = {};
  segment.startFrame = start;
  segment.endFrame = end;
  segment.matrix = TextTransformValueAt(modifiers, glyph, anchor, left, std::nextafter(start, end));
  auto endMatrix = TextTransformValueAt(modifiers, glyph, anchor, left, std::nextafter(end, start));
  TextAffineInterval range = {};
  auto openStart = std::nextafter(start, end);
  auto openEnd = std::nextafter(end, start);
  bool certified = false;
  double linearGap = 0;
  double translateGap = 0;
  double middleLinear = 0;
  double middleTranslate = 0;
  if (openEnd > openStart &&
      TextTransformRangeAt(modifiers, glyph, anchor, left, openStart, openEnd, &range)) {
    linearGap = std::max(
        {TextIntervalChordGap(range.a, segment.matrix.getScaleX(), endMatrix.getScaleX()),
         TextIntervalChordGap(range.b, segment.matrix.getSkewY(), endMatrix.getSkewY()),
         TextIntervalChordGap(range.c, segment.matrix.getSkewX(), endMatrix.getSkewX()),
         TextIntervalChordGap(range.d, segment.matrix.getScaleY(), endMatrix.getScaleY())});
    translateGap = std::max(
        {TextIntervalChordGap(range.tx, segment.matrix.getTranslateX(), endMatrix.getTranslateX()),
         TextIntervalChordGap(range.ty, segment.matrix.getTranslateY(),
                              endMatrix.getTranslateY())});
    // The enclosure alone cannot see a bow that stays inside a wide component range, so the
    // midpoint is also compared against the chord the animation actually interpolates.
    auto middle = TextTransformValueAt(modifiers, glyph, anchor, left, start + (end - start) / 2);
    TextMatrixMidpointGap(segment.matrix, endMatrix, middle, &middleLinear, &middleTranslate);
    certified = linearGap <= linearTolerance && translateGap <= translateTolerance &&
                middleLinear <= linearTolerance && middleTranslate <= translateTolerance;
  }
  if (certified) {
    size_t existing = segments->empty() ? 0 : segments->size() + 1;
    if (!budget->reserve(segments->empty() ? 2 : 1, existing)) {
      return false;
    }
    segments->push_back(segment);
    return true;
  }
  double middle = start + (end - start) / 2;
  if (depth >= budget->maxDepth || middle <= start || middle >= end) {
    return false;
  }
  return CompileTextTransformInterval(modifiers, glyph, anchor, left, start, middle, depth + 1,
                                      linearTolerance, translateTolerance, budget, segments) &&
         CompileTextTransformInterval(modifiers, glyph, anchor, left, middle, end, depth + 1,
                                      linearTolerance, translateTolerance, budget, segments);
}

TextCertificateResult SVGWriter::buildTextAlphaCertificate(
    const Layer* layer, const Text* text, const std::vector<const TextModifier*>& modifiers,
    const std::vector<double>& frames, const TextOpacitySamples& opacitySamples,
    const TextLeafGlyphMap& leafGlyphs, double duration, double frameRate, bool periodic) {
  if (layer == nullptr || text == nullptr || opacitySamples.empty() || frames.size() < 2 ||
      duration <= 0 || frameRate <= 0) {
    return TextCertificateResult::NotApplicable;
  }
  auto glyphCount = TextGlyphCount(*text);
  if (glyphCount == 0) {
    return TextCertificateResult::NotApplicable;
  }
  std::vector<TextAlphaFactor> sources = {};
  for (const auto* modifier : modifiers) {
    auto* binding = _animWriter.FindBinding(modifier, "alpha");
    TextSelectorFactors factors(modifier->selectors, glyphCount, _animWriter);
    if (binding == nullptr && !factors.animated()) {
      continue;
    }
    TextAlphaFactor source = {};
    source.channel = binding != nullptr ? binding->channel : nullptr;
    source.fallback = modifier->alpha;
    source.binding = binding;
    source.mergedFrameRate = frameRate;
    source.factors = std::move(factors);
    sources.push_back(std::move(source));
  }
  if (sources.empty()) {
    return TextCertificateResult::NotApplicable;
  }
  std::vector<double> certificateFrames = {0, duration};
  for (const auto* modifier : modifiers) {
    auto* alpha = _animWriter.FindBinding(modifier, "alpha");
    std::vector<double> keys = {};
    if (alpha != nullptr && SVGTrackCompiler::CollectFrames(alpha->channel, duration, &keys)) {
      certificateFrames.insert(certificateFrames.end(), keys.begin(), keys.end());
    }
    for (const auto* selector : modifier->selectors) {
      for (const auto* name : TextSelectorChannelNames) {
        auto* binding = _animWriter.FindBinding(selector, name);
        if (binding == nullptr ||
            !SVGTrackCompiler::CollectFrames(binding->channel, duration, &keys)) {
          continue;
        }
        certificateFrames.insert(certificateFrames.end(), keys.begin(), keys.end());
      }
    }
  }
  {
    std::vector<const SVGAnimationBinding*> clocks = {};
    for (const auto& source : sources) {
      clocks.push_back(source.binding);
    }
    AppendWrapFrames(clocks, duration, frameRate, &certificateFrames);
  }
  std::sort(certificateFrames.begin(), certificateFrames.end());
  certificateFrames.erase(std::unique(certificateFrames.begin(), certificateFrames.end()),
                          certificateFrames.end());
  for (auto& frame : certificateFrames) {
    frame = std::clamp(frame, 0.0, duration);
  }
  SVGTrackBudget budget = {};
  budget.maxSamplesPerTrack = std::max<size_t>(2, _budget.maxSamplesPerTrack);
  budget.maxTotalSamples = _budget.maxTotalSamples;
  budget.maxDepth = _budget.maxSubdivisionDepth;
  budget.alphaTolerance =
      std::clamp(static_cast<double>(_exportOptions.animation.maxAlphaError), 1e-6, 1.0);
  // A certificate failure falls back to the sampled tracks, so it must not latch the export budget.
  std::unordered_map<size_t, std::vector<TextAlphaSegment>> compiled = {};
  for (const auto& entry : opacitySamples.front()) {
    auto glyphIter = leafGlyphs.find(entry.first);
    if (glyphIter == leafGlyphs.end() || glyphIter->second >= glyphCount) {
      return TextCertificateResult::Failed;
    }
    auto glyph = glyphIter->second;
    if (compiled.count(glyph) != 0) {
      continue;
    }
    TextAlphaLeafModel model = {};
    for (const auto& source : sources) {
      model.sources.push_back(&source);
    }
    model.glyph = glyph;
    bool resolved = false;
    for (size_t index = 0; index < frames.size(); index++) {
      auto product = TextAlphaProductValue(model, frames[index]);
      if (product <= 1e-6) {
        continue;
      }
      auto sample = opacitySamples[index].find(entry.first);
      if (sample == opacitySamples[index].end()) {
        continue;
      }
      model.baseAlpha = sample->second / product;
      resolved = true;
      break;
    }
    if (!resolved) {
      continue;
    }
    std::vector<TextAlphaSegment> segments = {};
    if (!CompileTextAlphaLeaf(model, certificateFrames, &budget, &segments)) {
      addWarning("text alpha track could not be certified; sampled keys are kept.",
                 "text-alpha-certificate", SVGDiagnosticAction::Approximated, layer);
      return TextCertificateResult::Failed;
    }
    bool valid = true;
    for (size_t index = 0; index < frames.size() && valid; index++) {
      // At a looping seam the runtime has already wrapped to the next period, so that sample is
      // not comparable with the unwrapped left limit the interval certificate produces.
      if (periodic && frames[index] >= duration) {
        break;
      }
      auto sample = opacitySamples[index].find(entry.first);
      if (sample == opacitySamples[index].end()) {
        valid = false;
        break;
      }
      auto expected = model.baseAlpha * TextAlphaProductValue(model, frames[index]);
      valid = std::fabs(expected - sample->second) <= budget.alphaTolerance;
    }
    if (!valid) {
      return TextCertificateResult::Failed;
    }
    compiled[glyph] = std::move(segments);
  }
  if (compiled.empty()) {
    return TextCertificateResult::Failed;
  }
  for (const auto& entry : opacitySamples.front()) {
    auto glyphIter = leafGlyphs.find(entry.first);
    if (glyphIter == leafGlyphs.end()) {
      continue;
    }
    auto segmentIter = compiled.find(glyphIter->second);
    if (segmentIter == compiled.end()) {
      continue;
    }
    const auto& segments = segmentIter->second;
    SVGPreparedLeafOpacityTrack track = {};
    track.timing.durationSeconds = duration / frameRate;
    for (const auto& segment : segments) {
      track.keyTimes.push_back(std::clamp(segment.startFrame / duration, 0.0, 1.0));
      track.values.push_back(segment.startValue);
    }
    track.keyTimes.push_back(1.0);
    track.values.push_back(segments.back().endValue);
    bool changed = false;
    for (auto value : track.values) {
      changed = changed || std::fabs(value - track.values.front()) > budget.alphaTolerance;
    }
    if (!changed) {
      _leafOpacityTracks.erase(entry.first);
      continue;
    }
    _leafOpacityTracks[entry.first] = std::move(track);
  }
  return TextCertificateResult::Certified;
}

static TextTransformChannel TextTransformChannelOf(const SVGAnimationWriter& writer,
                                                   const Node* node, const char* name,
                                                   double fallback) {
  auto* binding = writer.FindBinding(node, name);
  return {binding != nullptr ? binding->channel : nullptr, fallback, binding, 0};
}

TextCertificateResult SVGWriter::buildTextTransformCertificate(
    const Layer* layer, const Text* text, const std::vector<const TextModifier*>& modifiers,
    const std::vector<double>& frames, const TextMatrixSamples& matrixSamples,
    const TextTransformBaseMap& bases, double duration, double frameRate, bool periodic) {
  if (layer == nullptr || text == nullptr || matrixSamples.empty() || bases.empty() ||
      frames.size() < 2 || duration <= 0 || frameRate <= 0) {
    return TextCertificateResult::NotApplicable;
  }
  auto glyphCount = TextGlyphCount(*text);
  if (glyphCount == 0) {
    return TextCertificateResult::NotApplicable;
  }
  std::vector<TextTransformModifier> sources = {};
  bool animated = false;
  for (const auto* modifier : modifiers) {
    TextTransformModifier source = {};
    source.modifier = modifier;
    source.factors = TextSelectorFactors(modifier->selectors, glyphCount, _animWriter);
    source.anchorX = TextTransformChannelOf(_animWriter, modifier, "anchor.x", modifier->anchor.x);
    source.anchorY = TextTransformChannelOf(_animWriter, modifier, "anchor.y", modifier->anchor.y);
    source.positionX =
        TextTransformChannelOf(_animWriter, modifier, "position.x", modifier->position.x);
    source.positionY =
        TextTransformChannelOf(_animWriter, modifier, "position.y", modifier->position.y);
    source.rotation = TextTransformChannelOf(_animWriter, modifier, "rotation", modifier->rotation);
    source.scaleX = TextTransformChannelOf(_animWriter, modifier, "scale.x", modifier->scale.x);
    source.scaleY = TextTransformChannelOf(_animWriter, modifier, "scale.y", modifier->scale.y);
    source.skew = TextTransformChannelOf(_animWriter, modifier, "skew", modifier->skew);
    source.skewAxis = TextTransformChannelOf(_animWriter, modifier, "skewAxis", modifier->skewAxis);
    source.anchorX.mergedFrameRate = frameRate;
    source.anchorY.mergedFrameRate = frameRate;
    source.positionX.mergedFrameRate = frameRate;
    source.positionY.mergedFrameRate = frameRate;
    source.rotation.mergedFrameRate = frameRate;
    source.scaleX.mergedFrameRate = frameRate;
    source.scaleY.mergedFrameRate = frameRate;
    source.skew.mergedFrameRate = frameRate;
    source.skewAxis.mergedFrameRate = frameRate;
    animated = animated || source.anchorX.channel != nullptr || source.anchorY.channel != nullptr ||
               source.positionX.channel != nullptr || source.positionY.channel != nullptr ||
               source.rotation.channel != nullptr || source.scaleX.channel != nullptr ||
               source.scaleY.channel != nullptr || source.skew.channel != nullptr ||
               source.skewAxis.channel != nullptr || source.factors.animated();
    sources.push_back(std::move(source));
  }
  if (!animated) {
    return TextCertificateResult::NotApplicable;
  }
  std::vector<double> certificateFrames = {0, duration};
  for (const auto& source : sources) {
    const TextTransformChannel* channels[] = {
        &source.anchorX, &source.anchorY, &source.positionX, &source.positionY, &source.rotation,
        &source.scaleX,  &source.scaleY,  &source.skew,      &source.skewAxis};
    for (const auto* channel : channels) {
      if (channel->channel == nullptr) {
        continue;
      }
      std::vector<double> keys = {};
      if (SVGTrackCompiler::CollectFrames(channel->channel, duration, &keys)) {
        certificateFrames.insert(certificateFrames.end(), keys.begin(), keys.end());
      }
    }
    for (const auto* selector : source.modifier->selectors) {
      for (const auto* name : TextSelectorChannelNames) {
        auto* binding = _animWriter.FindBinding(selector, name);
        if (binding == nullptr) {
          continue;
        }
        std::vector<double> keys = {};
        if (SVGTrackCompiler::CollectFrames(binding->channel, duration, &keys)) {
          certificateFrames.insert(certificateFrames.end(), keys.begin(), keys.end());
        }
      }
    }
  }
  {
    std::vector<const SVGAnimationBinding*> clocks = {};
    for (const auto& source : sources) {
      clocks.push_back(source.anchorX.binding);
      clocks.push_back(source.anchorY.binding);
      clocks.push_back(source.positionX.binding);
      clocks.push_back(source.positionY.binding);
      clocks.push_back(source.rotation.binding);
      clocks.push_back(source.scaleX.binding);
      clocks.push_back(source.scaleY.binding);
      clocks.push_back(source.skew.binding);
      clocks.push_back(source.skewAxis.binding);
    }
    AppendWrapFrames(clocks, duration, frameRate, &certificateFrames);
  }
  std::sort(certificateFrames.begin(), certificateFrames.end());
  certificateFrames.erase(std::unique(certificateFrames.begin(), certificateFrames.end()),
                          certificateFrames.end());
  for (auto& frame : certificateFrames) {
    frame = std::clamp(frame, 0.0, duration);
  }
  SVGTrackBudget budget = {};
  budget.maxSamplesPerTrack = std::max<size_t>(2, _budget.maxSamplesPerTrack);
  budget.maxTotalSamples = _budget.maxTotalSamples;
  budget.maxDepth = _budget.maxSubdivisionDepth;
  auto positionTolerance =
      std::clamp(static_cast<double>(_exportOptions.animation.maxPositionError), 1e-4, 1000.0);
  auto linearTolerance = std::min(0.01, positionTolerance);
  bool compiledAny = false;
  for (const auto& entry : bases) {
    const auto& baseEntry = entry.second;
    if (baseEntry.glyphIndex >= glyphCount) {
      return TextCertificateResult::Failed;
    }
    auto firstSample = matrixSamples.front().find(entry.first);
    if (firstSample == matrixSamples.front().end()) {
      return TextCertificateResult::Failed;
    }
    tgfx::Matrix modifiersAtStart = tgfx::Matrix::I();
    for (const auto& source : sources) {
      modifiersAtStart.preConcat(
          TextModifierMatrixAt(source, baseEntry.glyphIndex, baseEntry.anchor, 0));
    }
    tgfx::Matrix inverse = tgfx::Matrix::I();
    if (!modifiersAtStart.invert(&inverse)) {
      return TextCertificateResult::Failed;
    }
    // The prepared glyph matrix folds the modifier into the run matrix and pushes a residual
    // translation back into the blob, so only the product is stable. Solve the static factor that
    // maps the authored glyph outline into the sampled leaf space at frame zero.
    tgfx::Matrix left = firstSample->second;
    left.preConcat(inverse);
    bool valid = true;
    for (size_t index = 0; index < frames.size() && valid; index++) {
      if (periodic && frames[index] >= duration) {
        break;
      }
      auto iter = matrixSamples[index].find(entry.first);
      if (iter == matrixSamples[index].end()) {
        return TextCertificateResult::Failed;
      }
      // Samples come from a real prepared frame, so they use the runtime mapping rather than the
      // left limit of the certificate interval.
      auto expected = TextTransformValueAt(sources, baseEntry.glyphIndex, baseEntry.anchor, left,
                                           frames[index], false);
      const auto& actual = iter->second;
      bool frameValid =
          std::fabs(expected.getScaleX() - actual.getScaleX()) <= linearTolerance &&
          std::fabs(expected.getSkewY() - actual.getSkewY()) <= linearTolerance &&
          std::fabs(expected.getSkewX() - actual.getSkewX()) <= linearTolerance &&
          std::fabs(expected.getScaleY() - actual.getScaleY()) <= linearTolerance &&
          std::fabs(expected.getTranslateX() - actual.getTranslateX()) <= positionTolerance &&
          std::fabs(expected.getTranslateY() - actual.getTranslateY()) <= positionTolerance;
      valid = frameValid;
    }
    if (!valid) {
      return TextCertificateResult::Failed;
    }
    std::vector<TextTransformSegment> segments = {};
    bool certified = true;
    for (size_t index = 0; index + 1 < certificateFrames.size() && certified; index++) {
      certified = CompileTextTransformInterval(
          sources, baseEntry.glyphIndex, baseEntry.anchor, left, certificateFrames[index],
          certificateFrames[index + 1], 0, linearTolerance, positionTolerance, &budget, &segments);
    }
    if (!certified || segments.empty()) {
      addWarning("text transform track could not be certified; sampled keys are kept.",
                 "text-transform-certificate", SVGDiagnosticAction::Approximated, layer);
      return TextCertificateResult::Failed;
    }
    SVGPreparedLeafTransformTrack track = {};
    track.timing.durationSeconds = duration / frameRate;
    track.matrixValues = true;
    for (const auto& segment : segments) {
      track.keyTimes.push_back(std::clamp(segment.startFrame / duration, 0.0, 1.0));
      track.matrices.push_back(segment.matrix);
    }
    track.keyTimes.push_back(1.0);
    track.matrices.push_back(TextTransformValueAt(sources, baseEntry.glyphIndex, baseEntry.anchor,
                                                  left, std::nextafter(duration, 0.0)));
    bool changed = false;
    const auto& firstMatrix = track.matrices.front();
    for (const auto& matrix : track.matrices) {
      changed = changed || std::fabs(matrix.getScaleX() - firstMatrix.getScaleX()) > 1e-6f ||
                std::fabs(matrix.getSkewY() - firstMatrix.getSkewY()) > 1e-6f ||
                std::fabs(matrix.getSkewX() - firstMatrix.getSkewX()) > 1e-6f ||
                std::fabs(matrix.getScaleY() - firstMatrix.getScaleY()) > 1e-6f ||
                std::fabs(matrix.getTranslateX() - firstMatrix.getTranslateX()) > 1e-4f ||
                std::fabs(matrix.getTranslateY() - firstMatrix.getTranslateY()) > 1e-4f;
    }
    if (!changed) {
      _leafTransformTracks.erase(entry.first);
      continue;
    }
    _leafTransformTracks[entry.first] = std::move(track);
    compiledAny = true;
  }
  return compiledAny ? TextCertificateResult::Certified : TextCertificateResult::NotApplicable;
}

// Adds the authored anchor of the text-global glyph `glyphIndex` to `anchor`, so a modifier pivot
// stays correct even when the source prepare splits the text into different glyph runs per frame.
static void TextAuthoredAnchorAt(const Text* text, size_t glyphIndex, tgfx::Point* anchor) {
  if (text == nullptr || anchor == nullptr) {
    return;
  }
  size_t base = 0;
  for (const auto* run : text->glyphRuns) {
    if (run == nullptr) {
      continue;
    }
    auto count = run->glyphs.size();
    if (glyphIndex < base + count) {
      auto index = glyphIndex - base;
      if (index < run->anchors.size()) {
        anchor->x += run->anchors[index].x;
        anchor->y += run->anchors[index].y;
      }
      return;
    }
    base += count;
  }
}

// Extends a sampled forward track into one full ping-pong period: the forward half followed by its
// mirror. Mirrors ApplyPingPong so a repeated sampled track reverses instead of restarting.
template <typename T>
static void MirrorSampledTrack(std::vector<double>* keyTimes, std::vector<T>* values) {
  if (keyTimes == nullptr || values == nullptr || keyTimes->size() != values->size() ||
      values->size() < 2) {
    return;
  }
  auto forwardTimes = *keyTimes;
  auto forwardValues = *values;
  size_t count = forwardValues.size();
  for (size_t i = count - 1; i-- > 0;) {
    values->push_back(forwardValues[i]);
    keyTimes->push_back(2.0 - forwardTimes[i]);
  }
  for (auto& time : *keyTimes) {
    time *= 0.5;
  }
}

// Applies the source clock to a sampled opacity track. Ping-pong doubles the sampled period; loop
// and delay are carried by the SMIL timing attributes, and a paused driver emits no track at all.
static void ApplyLeafTiming(const SVGLeafTiming& clock, SVGPreparedLeafOpacityTrack* track) {
  track->timing = clock;
  if (!clock.mirror) {
    return;
  }
  MirrorSampledTrack(&track->keyTimes, &track->values);
  track->timing.mirror = false;
  track->timing.durationSeconds *= 2.0;
}

static void ApplyLeafTiming(const SVGLeafTiming& clock, SVGPreparedLeafTransformTrack* track) {
  track->timing = clock;
  if (!clock.mirror) {
    return;
  }
  MirrorSampledTrack(&track->keyTimes, &track->matrices);
  track->timing.mirror = false;
  track->timing.durationSeconds *= 2.0;
}

static void ApplyLeafTiming(const SVGLeafTiming& clock, SVGPreparedLeafPaintTrack* track) {
  track->timing = clock;
  if (!clock.mirror) {
    return;
  }
  auto times = track->keyTimes;
  auto colors = track->colors;
  auto alphas = track->alphas;
  auto widths = track->strokeWidths;
  size_t count = times.size();
  if (count < 2) {
    return;
  }
  for (size_t i = count - 1; i-- > 0;) {
    track->keyTimes.push_back(2.0 - times[i]);
    track->colors.push_back(colors[i]);
    track->alphas.push_back(alphas[i]);
    track->strokeWidths.push_back(widths[i]);
  }
  for (auto& time : track->keyTimes) {
    time *= 0.5;
  }
  track->timing.mirror = false;
  track->timing.durationSeconds *= 2.0;
}

bool SVGWriter::buildTextTracks(const Layer* layer) {
  _leafOpacityTracks.clear();
  _leafTransformTracks.clear();
  std::vector<const TextModifier*> modifiers = {};
  collectAnimatedTextModifiers(layer->contents, &modifiers);
  std::vector<const RangeSelector*> selectors = {};
  collectAnimatedTextSelectors(layer->contents, &selectors);
  std::vector<const Text*> texts = {};
  collectAnimatedTextNodes(layer->contents, &texts);
  if ((modifiers.empty() && selectors.empty() && texts.empty()) || _context->session == nullptr) {
    return false;
  }
  const Text* certifiedText = nullptr;
  bool singleText = texts.empty();
  if (singleText) {
    for (const auto* element : layer->contents) {
      if (element == nullptr) {
        singleText = false;
        break;
      }
      auto type = element->nodeType();
      if (type == NodeType::Text) {
        if (certifiedText != nullptr) {
          singleText = false;
          break;
        }
        certifiedText = static_cast<const Text*>(element);
      } else if (type == NodeType::Group || type == NodeType::TextBox) {
        singleText = false;
        break;
      }
    }
    if (certifiedText == nullptr) {
      singleText = false;
    }
  }
  std::vector<const TextModifier*> allModifiers = {};
  collectTextModifiers(layer->contents, &allModifiers);
  bool transformCertifiable = singleText && !allModifiers.empty();
  if (transformCertifiable) {
    static const char* transformNames[] = {"anchor.x",   "anchor.y", "position.x",
                                           "position.y", "rotation", "scale.x",
                                           "scale.y",    "skew",     "skewAxis"};
    bool animatedTransform = false;
    for (const auto* modifier : allModifiers) {
      for (const auto* name : transformNames) {
        animatedTransform = animatedTransform || _animWriter.FindBinding(modifier, name) != nullptr;
      }
      for (const auto* selector : modifier->selectors) {
        for (const auto* name : TextSelectorChannelNames) {
          animatedTransform =
              animatedTransform || _animWriter.FindBinding(selector, name) != nullptr;
        }
      }
    }
    transformCertifiable = animatedTransform;
  }
  TextTransformBaseMap transformBases = {};
  static const char* names[] = {
      "alpha",   "anchor.x", "anchor.y", "position.x", "position.y",  "rotation",   "scale.x",
      "scale.y", "skew",     "skewAxis", "fillColor",  "strokeColor", "strokeWidth"};
  const SVGAnimationBinding* primary = nullptr;
  std::vector<const SVGAnimationBinding*> clockBindings = {};
  bool hasOpacity = false;
  bool hasTransform = false;
  bool hasPaint = false;
  for (const auto* modifier : modifiers) {
    for (const auto* name : names) {
      auto* binding = _animWriter.FindBinding(modifier, name);
      if (binding == nullptr) {
        continue;
      }
      primary = binding;
      clockBindings.push_back(binding);
      std::string channelName = name;
      hasOpacity = hasOpacity || channelName == "alpha";
      hasPaint = hasPaint || channelName == "fillColor" || channelName == "strokeColor" ||
                 channelName == "strokeWidth";
      hasTransform = hasTransform || (channelName != "alpha" && channelName != "fillColor" &&
                                      channelName != "strokeColor" && channelName != "strokeWidth");
    }
  }
  static const char* selectorNames[] = {"start", "end", "offset", "easeIn", "easeOut", "weight"};
  bool hasSelectorAnimation = false;
  for (const auto* selector : selectors) {
    for (const auto* name : selectorNames) {
      auto* binding = _animWriter.FindBinding(selector, name);
      if (binding == nullptr) {
        continue;
      }
      primary = binding;
      clockBindings.push_back(binding);
      hasSelectorAnimation = true;
    }
  }
  static const char* textNames[] = {"fontSize", "letterSpacing"};
  for (const auto* text : texts) {
    for (const auto* name : textNames) {
      auto* binding = _animWriter.FindBinding(text, name);
      if (binding == nullptr) {
        continue;
      }
      primary = binding;
      clockBindings.push_back(binding);
      hasTransform = true;
    }
  }
  if (hasSelectorAnimation) {
    std::vector<const TextModifier*> allModifiers = {};
    collectTextModifiers(layer->contents, &allModifiers);
    for (const auto* modifier : allModifiers) {
      if (std::fabs(modifier->alpha - 1.0f) > 1e-6f) {
        hasOpacity = true;
      }
      if (modifier->anchor.x != 0 || modifier->anchor.y != 0 || modifier->position.x != 0 ||
          modifier->position.y != 0 || modifier->rotation != 0 || modifier->scale.x != 1 ||
          modifier->scale.y != 1 || modifier->skew != 0 || modifier->skewAxis != 0) {
        hasTransform = true;
      }
      if ((modifier->fillColor.has_value() && modifier->fillColor->alpha > 0) ||
          (modifier->strokeColor.has_value() && modifier->strokeColor->alpha > 0) ||
          (modifier->strokeWidth.has_value() && modifier->strokeWidth.value() != 0)) {
        hasPaint = true;
      }
    }
  }
  if (!hasOpacity && !hasTransform && !hasPaint) {
    return true;
  }
  if (primary == nullptr || clockBindings.empty()) {
    return false;
  }
  // Every driven channel shares one SMIL timeline. The merged period is an exact common multiple of
  // the source periods, so sampling that window keeps each animation's own phase and loop seam.
  double totalSeconds = 0;
  double mergedFrameRate = 0;
  bool repeatIndefinite = false;
  bool paused = false;
  if (!MergeSampledClock(clockBindings, &totalSeconds, &mergedFrameRate, &repeatIndefinite,
                         &paused)) {
    addWarning("text animation requires a bounded common source clock.", "text-animation-clock",
               SVGDiagnosticAction::Rejected, layer);
    return false;
  }
  if (paused) {
    return true;
  }
  SVGLeafTiming leafTiming = {};
  leafTiming.durationSeconds = totalSeconds;
  leafTiming.repeatIndefinite = repeatIndefinite;
  double duration = totalSeconds * mergedFrameRate;
  if (!(duration > 0)) {
    return false;
  }
  double frameRate = mergedFrameRate > 0 ? mergedFrameRate : 60.0;
  size_t maxSamples = std::max<size_t>(2, _budget.maxSamplesPerTrack);
  // The merged window expands one segment per sampled frame, so it consumes the shared
  // common-period quota before any of those samples are built.
  if (_context->budget != nullptr &&
      !_context->budget->consume(SVGBudgetKind::CommonPeriodSegments,
                                 static_cast<size_t>(duration) + 1)) {
    addWarning("text animation exceeds the shared common-period segment budget.", "budget-exceeded",
               SVGDiagnosticAction::Rejected, layer);
    return false;
  }
  size_t frameCount = static_cast<size_t>(leafTiming.durationSeconds * frameRate) + 1;
  if (frameCount > maxSamples) {
    addWarning("text animation exceeds the per-track sample budget.", "text-animation-budget",
               SVGDiagnosticAction::Rejected, layer);
    return false;
  }
  std::vector<double> frames = {};
  for (size_t frame = 0; frame < frameCount; ++frame) {
    frames.push_back(static_cast<double>(frame));
  }
  if (frames.back() != duration) {
    frames.push_back(duration);
  }
  using OpacityMap = std::unordered_map<SVGPreparedLeafKey, double, SVGPreparedLeafKeyHash>;
  struct TransformSample {
    tgfx::Matrix matrix = {};
    float fontScale = 1;
  };
  using TransformMap =
      std::unordered_map<SVGPreparedLeafKey, TransformSample, SVGPreparedLeafKeyHash>;
  struct PaintSample {
    std::string color = {};
    double alpha = 1;
    double width = 0;
    bool stroke = false;
  };
  using PaintMap = std::unordered_map<SVGPreparedLeafKey, PaintSample, SVGPreparedLeafKeyHash>;
  struct FrameSample {
    OpacityMap opacity = {};
    TransformMap transform = {};
    PaintMap paint = {};
  };
  std::vector<FrameSample> samples = {};
  samples.reserve(frames.size());
  TextLeafGlyphMap leafGlyphs = {};
  for (auto frame : frames) {
    auto timeUs = static_cast<int64_t>(std::llround(frame / frameRate * 1000000.0));
    auto snapshot = _context->session->PrepareFrame(timeUs);
    if (snapshot == nullptr) {
      addWarning("text animation frame evaluation failed.", "text-animation-frame",
                 SVGDiagnosticAction::Rejected, layer);
      return false;
    }
    const SVGInstanceLayerSnapshot* layerSnapshot = nullptr;
    for (const auto& candidate : snapshot->layers) {
      if (candidate.source == layer && candidate.instancePath == currentScopePath()) {
        layerSnapshot = &candidate;
        break;
      }
    }
    if (layerSnapshot == nullptr) {
      return false;
    }
    FrameSample sample = {};
    SVGPreparedGlyphCursors glyphCursors = {};
    for (const auto& op : layerSnapshot->draws) {
      if (op.textBlob == nullptr || op.paintSnapshots.size() != op.paints.size()) {
        continue;
      }
      size_t glyphIndex = SVGPreparedEmitter::TakeGlyphOrdinal(op, &glyphCursors);
      for (const auto& run : *op.textBlob) {
        for (size_t index = 0; index < run.glyphCount; ++index, ++glyphIndex) {
          auto transformKey = SVGPreparedEmitter::LeafKey(
              op, glyphIndex, tgfx::VectorPaintSnapshot::Role::Base, layerSnapshot);
          auto glyphMatrix = SVGPreparedEmitter::GlyphMatrix(run, index);
          auto matrix = glyphMatrix;
          matrix.postConcat(op.matrix);
          sample.transform[transformKey] = {matrix, run.font.getSize()};
          if (transformCertifiable) {
            tgfx::Point anchor = {run.font.getAdvance(run.glyphs[index]) * 0.5f, 0};
            TextAuthoredAnchorAt(certifiedText, glyphIndex, &anchor);
            transformBases.emplace(transformKey, TextTransformBase{anchor, glyphIndex});
          }
          for (size_t paintIndex = 0; paintIndex < op.paintSnapshots.size(); ++paintIndex) {
            auto key = SVGPreparedEmitter::LeafKey(
                op, glyphIndex, op.paintSnapshots[paintIndex].role, layerSnapshot);
            leafGlyphs[key] = glyphIndex;
            const auto& paintSnapshot = op.paintSnapshots[paintIndex];
            // The leaf opacity track replaces the whole scope / Painter / glyph alpha product, not
            // only the glyph factor, so an animated Fill.alpha stays part of the same expression.
            sample.opacity[key] = paintSnapshot.scopePainterAlpha * paintSnapshot.glyphAlpha;
            if (paintSnapshot.shaderIsSolid) {
              PaintSample paint = {};
              paint.color = SVGPreparedEmitter::ColorString(paintSnapshot.shaderSolidColor);
              paint.alpha = paintSnapshot.shaderSolidColor.alpha;
              paint.width = op.paints[paintIndex].stroke.width;
              paint.stroke = op.paints[paintIndex].style == tgfx::PaintStyle::Stroke;
              sample.paint[key] = std::move(paint);
            }
          }
        }
      }
    }
    samples.push_back(std::move(sample));
  }
  if (samples.empty()) {
    return false;
  }
  // Every leaf is checked, not only the leaves a TextModifier alpha channel reaches: a Painter
  // alpha animation changes the same product and must land in the same expression.
  {
    for (const auto& entry : samples.front().opacity) {
      bool present = true;
      bool changed = false;
      double baseline = entry.second;
      std::vector<double> values = {};
      for (const auto& sample : samples) {
        auto iter = sample.opacity.find(entry.first);
        if (iter == sample.opacity.end() || !std::isfinite(iter->second)) {
          present = false;
          break;
        }
        changed = changed || std::fabs(iter->second - baseline) > 1e-4;
        values.push_back(iter->second);
      }
      if (!present || !changed) {
        continue;
      }
      SVGPreparedLeafOpacityTrack track = {};
      track.timing.durationSeconds = duration / frameRate;
      for (size_t i = 0; i < frames.size(); ++i) {
        track.keyTimes.push_back(std::clamp(frames[i] / duration, 0.0, 1.0));
        track.values.push_back(values[i]);
      }
      _leafOpacityTracks[entry.first] = std::move(track);
    }
  }
  // Certificate scope: one top-level Text and per-glyph selector factors. The sampled frames above
  // act as the verification oracle for the per-leaf models.
  bool alphaCertifiable = singleText && !allModifiers.empty();
  if (alphaCertifiable) {
    bool alphaAnimated = false;
    for (const auto* modifier : allModifiers) {
      for (const auto* name : names) {
        auto* binding = _animWriter.FindBinding(modifier, name);
        if (binding == nullptr) {
          continue;
        }
        if (std::string(name) != "alpha") {
          alphaCertifiable = false;
          break;
        }
        alphaAnimated = true;
      }
      if (!alphaCertifiable) {
        break;
      }
      for (const auto* selector : modifier->selectors) {
        for (const auto* name : TextSelectorChannelNames) {
          alphaAnimated = alphaAnimated || _animWriter.FindBinding(selector, name) != nullptr;
        }
      }
    }
    alphaCertifiable = alphaCertifiable && alphaAnimated;
  }
  if (alphaCertifiable) {
    TextOpacitySamples opacitySamples = {};
    opacitySamples.reserve(samples.size());
    for (const auto& sample : samples) {
      opacitySamples.push_back(sample.opacity);
    }
    auto alphaCertificate =
        buildTextAlphaCertificate(layer, certifiedText, allModifiers, frames, opacitySamples,
                                  leafGlyphs, duration, frameRate, repeatIndefinite);
    if (alphaCertificate == TextCertificateResult::Failed && _animationStrict) {
      _rejected = true;
      return false;
    }
  }
  TextMatrixSamples matrixSamples = {};
  if (transformCertifiable) {
    matrixSamples.reserve(samples.size());
    for (const auto& sample : samples) {
      std::unordered_map<SVGPreparedLeafKey, tgfx::Matrix, SVGPreparedLeafKeyHash> frame = {};
      for (const auto& entry : sample.transform) {
        frame[entry.first] = entry.second.matrix;
      }
      matrixSamples.push_back(std::move(frame));
    }
  }
  if (hasTransform) {
    for (const auto& entry : samples.front().transform) {
      bool present = true;
      bool changed = false;
      const auto& baseline = entry.second;
      std::vector<tgfx::Matrix> matrices = {};
      for (const auto& sample : samples) {
        auto iter = sample.transform.find(entry.first);
        if (iter == sample.transform.end()) {
          present = false;
          break;
        }
        auto matrix = iter->second.matrix;
        if (baseline.fontScale > 0 && iter->second.fontScale > 0) {
          auto ratio = iter->second.fontScale / baseline.fontScale;
          if (std::fabs(ratio - 1.0f) > 1e-6f) {
            auto scale = tgfx::Matrix::MakeScale(ratio, ratio);
            scale.postConcat(matrix);
            matrix = scale;
          }
        }
        float epsilon = 1e-4f;
        changed = changed ||
                  std::fabs(matrix.getScaleX() - baseline.matrix.getScaleX()) > epsilon ||
                  std::fabs(matrix.getScaleY() - baseline.matrix.getScaleY()) > epsilon ||
                  std::fabs(matrix.getSkewX() - baseline.matrix.getSkewX()) > epsilon ||
                  std::fabs(matrix.getSkewY() - baseline.matrix.getSkewY()) > epsilon ||
                  std::fabs(matrix.getTranslateX() - baseline.matrix.getTranslateX()) > epsilon ||
                  std::fabs(matrix.getTranslateY() - baseline.matrix.getTranslateY()) > epsilon;
        matrices.push_back(matrix);
      }
      if (!present || !changed) {
        continue;
      }
      SVGPreparedLeafTransformTrack track = {};
      track.timing.durationSeconds = duration / frameRate;
      for (size_t i = 0; i < frames.size(); ++i) {
        track.keyTimes.push_back(std::clamp(frames[i] / duration, 0.0, 1.0));
        track.matrices.push_back(matrices[i]);
      }
      _leafTransformTracks[entry.first] = std::move(track);
    }
  }
  if (transformCertifiable) {
    auto transformCertificate =
        buildTextTransformCertificate(layer, certifiedText, allModifiers, frames, matrixSamples,
                                      transformBases, duration, frameRate, repeatIndefinite);
    if (transformCertificate == TextCertificateResult::Failed && _animationStrict) {
      _rejected = true;
      return false;
    }
  }
  if (hasPaint) {
    for (size_t i = 1; i < samples.size(); ++i) {
      if (samples[i].paint.size() != samples.front().paint.size()) {
        addWarning("TextModifier paint animation changes the paint topology across frames.",
                   "text-paint-topology", SVGDiagnosticAction::Rejected, layer);
        return false;
      }
      for (const auto& entry : samples[i].paint) {
        if (samples.front().paint.find(entry.first) == samples.front().paint.end()) {
          addWarning("TextModifier paint animation changes the paint topology across frames.",
                     "text-paint-topology", SVGDiagnosticAction::Rejected, layer);
          return false;
        }
      }
    }
    for (const auto& entry : samples.front().paint) {
      bool present = true;
      bool colorChanged = false;
      bool alphaChanged = false;
      bool widthChanged = false;
      const auto& baseline = entry.second;
      std::vector<std::string> colors = {};
      std::vector<double> alphas = {};
      std::vector<double> widths = {};
      for (const auto& sample : samples) {
        auto iter = sample.paint.find(entry.first);
        if (iter == sample.paint.end()) {
          present = false;
          break;
        }
        colorChanged = colorChanged || iter->second.color != baseline.color;
        widthChanged = widthChanged || std::fabs(iter->second.width - baseline.width) > 1e-4;
        // fill-opacity / stroke-opacity are absolute multipliers, not a ratio to the first sample.
        if (std::isfinite(iter->second.alpha) && std::isfinite(baseline.alpha) &&
            std::fabs(iter->second.alpha - baseline.alpha) > 1e-4) {
          alphaChanged = true;
        }
        alphas.push_back(std::isfinite(iter->second.alpha) ? iter->second.alpha : baseline.alpha);
        colors.push_back(iter->second.color);
        widths.push_back(iter->second.width);
      }
      if (!present || (!colorChanged && !alphaChanged && !widthChanged)) {
        continue;
      }
      SVGPreparedLeafPaintTrack track = {};
      track.timing.durationSeconds = duration / frameRate;
      track.stroke = baseline.stroke;
      track.hasColor = colorChanged;
      track.hasAlpha = alphaChanged;
      track.hasWidth = widthChanged;
      track.colors = std::move(colors);
      track.alphas = std::move(alphas);
      track.strokeWidths = std::move(widths);
      for (size_t i = 0; i < frames.size(); ++i) {
        track.keyTimes.push_back(std::clamp(frames[i] / duration, 0.0, 1.0));
      }
      _leafPaintTracks[entry.first] = std::move(track);
    }
  }
  // Every sampled and certified track inherits the same source clock. Ping-pong mirroring doubles
  // the period exactly once here, and the SMIL timing attributes carry loop / delay / paused.
  for (auto& entry : _leafOpacityTracks) {
    ApplyLeafTiming(leafTiming, &entry.second);
  }
  for (auto& entry : _leafTransformTracks) {
    ApplyLeafTiming(leafTiming, &entry.second);
  }
  for (auto& entry : _leafPaintTracks) {
    ApplyLeafTiming(leafTiming, &entry.second);
  }
  return !_leafOpacityTracks.empty() || !_leafTransformTracks.empty() || !_leafPaintTracks.empty();
}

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
static bool MergeSampledClock(const std::vector<const SVGAnimationBinding*>& bindings,
                              double* totalSeconds, double* frameRate, bool* repeatIndefinite,
                              bool* paused) {
  if (bindings.empty() || totalSeconds == nullptr || frameRate == nullptr ||
      repeatIndefinite == nullptr || paused == nullptr) {
    return false;
  }
  constexpr int64_t MicrosecondsPerSecond = 1000000;
  constexpr int64_t MaxPeriodSeconds = 10000;
  auto gcd = [](int64_t left, int64_t right) {
    int64_t a = std::abs(left);
    int64_t b = std::abs(right);
    while (b != 0) {
      auto next = a % b;
      a = b;
      b = next;
    }
    return a;
  };
  int64_t ticks = 1;
  double rate = 0;
  bool anyRepeat = false;
  bool anyPaused = false;
  bool anyPlaying = false;
  for (const auto* binding : bindings) {
    if (binding == nullptr || binding->animation == nullptr) {
      return false;
    }
    const auto* animation = binding->animation;
    if (animation->duration <= 0 || animation->frameRate <= 0) {
      return false;
    }
    // Ping-pong is one 2D period; sampling it forward covers the mirrored half exactly once.
    auto period =
        static_cast<double>(animation->duration) / static_cast<double>(animation->frameRate);
    if (animation->loop == LoopMode::PingPong) {
      period *= 2.0;
    }
    auto periodTicks = std::llround(period * static_cast<double>(MicrosecondsPerSecond));
    if (periodTicks <= 0) {
      return false;
    }
    auto divisor = gcd(ticks, periodTicks);
    if (divisor == 0) {
      return false;
    }
    auto reduced = ticks / divisor;
    if ((MaxPeriodSeconds * MicrosecondsPerSecond) / periodTicks < reduced) {
      return false;
    }
    ticks = reduced * periodTicks;
    rate = std::max(rate, static_cast<double>(animation->frameRate));
    anyRepeat = anyRepeat || !binding->playing || animation->loop != LoopMode::Once;
    anyPaused = anyPaused || !binding->playing;
    anyPlaying = anyPlaying || binding->playing;
  }
  if (anyPaused && anyPlaying) {
    return false;
  }
  *totalSeconds = static_cast<double>(ticks) / static_cast<double>(MicrosecondsPerSecond);
  *frameRate = rate;
  *repeatIndefinite = anyRepeat;
  *paused = anyPaused;
  return true;
}

static std::string TextDiscreteValue(const KeyValue& value) {
  if (auto* text = std::get_if<std::string>(&value)) {
    return "s" + std::to_string(text->size()) + ":" + *text;
  }
  if (auto* boolean = std::get_if<bool>(&value)) {
    return *boolean ? "b1" : "b0";
  }
  if (auto* number = std::get_if<int>(&value)) {
    return "i" + std::to_string(*number);
  }
  return "?";
}

bool SVGWriter::hasDiscreteTextAnimation(const Layer* layer) const {
  if (layer == nullptr || _animWriter.plan() == nullptr) {
    return false;
  }
  std::vector<const Text*> texts = {};
  collectAnimatedTextNodes(layer->contents, &texts);
  static const char* names[] = {"text", "fontFamily", "fontStyle", "fauxBold", "fauxItalic"};
  for (const auto* text : texts) {
    for (const auto* name : names) {
      if (_animWriter.FindBinding(text, name) != nullptr) {
        return true;
      }
    }
  }
  return false;
}

bool SVGWriter::buildTextVariants(const Layer* layer) {
  _textVariants.clear();
  _textVariantSegments.clear();
  if (layer == nullptr || _context->session == nullptr) {
    return false;
  }
  std::vector<const Text*> texts = {};
  collectAnimatedTextNodes(layer->contents, &texts);
  static const char* names[] = {"text", "fontFamily", "fontStyle", "fauxBold", "fauxItalic"};
  std::vector<std::pair<const Text*, const char*>> channels = {};
  const SVGAnimationBinding* primary = nullptr;
  for (const auto* text : texts) {
    for (const auto* name : names) {
      auto* binding = _animWriter.FindBinding(text, name);
      if (binding == nullptr) {
        continue;
      }
      if (primary != nullptr && !CompatibleSampledClock(primary, binding)) {
        addWarning("text variants require a compatible source animation clock.",
                   "text-variant-clock", SVGDiagnosticAction::Rejected, text);
        return false;
      }
      primary = binding;
      channels.emplace_back(text, name);
    }
  }
  if (primary == nullptr || primary->animation->duration <= 0 || channels.empty()) {
    return false;
  }
  std::vector<const TextModifier*> animatedModifiers = {};
  collectAnimatedTextModifiers(layer->contents, &animatedModifiers);
  std::vector<const RangeSelector*> animatedSelectors = {};
  collectAnimatedTextSelectors(layer->contents, &animatedSelectors);
  bool hasContinuous = !animatedModifiers.empty() || !animatedSelectors.empty();
  static const char* modifierNames[] = {
      "anchor.x", "anchor.y", "position.x", "position.y", "rotation",    "scale.x",    "scale.y",
      "skew",     "skewAxis", "alpha",      "fillColor",  "strokeColor", "strokeWidth"};
  for (const auto* modifier : animatedModifiers) {
    for (const auto* name : modifierNames) {
      auto* binding = _animWriter.FindBinding(modifier, name);
      if (binding != nullptr && !CompatibleSampledClock(primary, binding)) {
        addWarning("text variants require a compatible source animation clock.",
                   "text-variant-clock", SVGDiagnosticAction::Rejected, modifier);
        return false;
      }
    }
  }
  static const char* selectorNames2[] = {"start", "end", "offset", "easeIn", "easeOut", "weight"};
  for (const auto* selector : animatedSelectors) {
    for (const auto* name : selectorNames2) {
      auto* binding = _animWriter.FindBinding(selector, name);
      if (binding != nullptr && !CompatibleSampledClock(primary, binding)) {
        addWarning("text variants require a compatible source animation clock.",
                   "text-variant-clock", SVGDiagnosticAction::Rejected, selector);
        return false;
      }
    }
  }
  for (const auto* text : texts) {
    for (const auto* name : {"fontSize", "letterSpacing"}) {
      auto* binding = _animWriter.FindBinding(text, name);
      if (binding == nullptr) {
        continue;
      }
      if (!CompatibleSampledClock(primary, binding)) {
        addWarning("text variants require a compatible source animation clock.",
                   "text-variant-clock", SVGDiagnosticAction::Rejected, text);
        return false;
      }
      hasContinuous = true;
    }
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
  std::vector<std::string> states = {};
  states.reserve(frames.size());
  for (auto frame : frames) {
    std::string state;
    for (const auto& entry : channels) {
      auto* binding = _animWriter.FindBinding(entry.first, entry.second);
      if (binding == nullptr) {
        continue;
      }
      state += std::to_string(reinterpret_cast<uintptr_t>(entry.first));
      state += ':';
      state += entry.second;
      state += '=';
      state += TextDiscreteValue(SVGTrackCompiler::Evaluate(binding->channel, frame));
      state += ';';
    }
    states.push_back(std::move(state));
  }
  std::vector<TextVariantSegment> segments = {};
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    if (frames[i] >= frames[i + 1]) {
      continue;
    }
    if (!segments.empty() && states[i] == states[segments.back().variant]) {
      segments.back().end = frames[i + 1];
      continue;
    }
    size_t variant = _textVariants.size();
    for (size_t candidate = 0; candidate < _textVariants.size(); ++candidate) {
      if (_textVariants[candidate].key == states[i]) {
        variant = candidate;
        break;
      }
    }
    if (variant == _textVariants.size()) {
      auto timeUs = static_cast<int64_t>(std::llround(frames[i] / frameRate * 1000000.0));
      auto snapshot = _context->session->PrepareFrame(timeUs);
      if (snapshot == nullptr) {
        return false;
      }
      TextVariant entry = {};
      entry.key = states[i];
      entry.frame = std::move(snapshot);
      _textVariants.push_back(std::move(entry));
    }
    TextVariantSegment segment = {};
    segment.start = frames[i] / duration;
    segment.end = frames[i + 1] / duration;
    segment.variant = variant;
    segments.push_back(segment);
  }
  if (segments.empty() || _textVariants.empty()) {
    return false;
  }
  _textVariantSegments = std::move(segments);
  _textVariantDurationSeconds = duration / frameRate;
  _textVariantLoop = primary->animation->loop;
  _textVariantPaused = !primary->playing;
  if (hasContinuous) {
    for (size_t index = 0; index < _textVariants.size(); ++index) {
      if (!buildVariantTracks(layer, &_textVariants[index], _textVariantSegments, index, duration,
                              frameRate)) {
        return false;
      }
    }
  }
  return true;
}

bool SVGWriter::buildVariantTracks(const Layer* layer, TextVariant* variant,
                                   const std::vector<TextVariantSegment>& segments,
                                   size_t variantIndex, double duration, double frameRate) {
  if (variant == nullptr || duration <= 0) {
    return false;
  }
  std::vector<double> frames = {};
  for (const auto& segment : segments) {
    if (segment.variant != variantIndex) {
      continue;
    }
    const auto first = std::llround(segment.start * duration);
    const auto last = std::llround(segment.end * duration);
    for (auto frame = first; frame <= last; ++frame) {
      frames.push_back(static_cast<double>(frame));
    }
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  if (frames.empty()) {
    // A discrete state that only exists between two whole frames still needs its visibility gate,
    // but it carries no continuous track; the captured variant frame is emitted as is.
    variant->opacity.clear();
    variant->transform.clear();
    variant->paint.clear();
    return true;
  }
  size_t maxSamples = std::max<size_t>(2, _budget.maxSamplesPerTrack);
  if (frames.size() > maxSamples) {
    addWarning("text variant exceeds the per-track sample budget.", "text-variant-budget",
               SVGDiagnosticAction::Rejected, layer);
    return false;
  }
  using OpacityMap = std::unordered_map<SVGPreparedLeafKey, double, SVGPreparedLeafKeyHash>;
  struct TransformSample {
    tgfx::Matrix matrix = {};
    float fontScale = 1;
  };
  using TransformMap =
      std::unordered_map<SVGPreparedLeafKey, TransformSample, SVGPreparedLeafKeyHash>;
  struct PaintSample {
    std::string color = {};
    double alpha = 1;
    double width = 0;
    bool stroke = false;
  };
  using PaintMap = std::unordered_map<SVGPreparedLeafKey, PaintSample, SVGPreparedLeafKeyHash>;
  struct FrameSample {
    OpacityMap opacity = {};
    TransformMap transform = {};
    PaintMap paint = {};
  };
  std::vector<FrameSample> samples = {};
  for (auto frame : frames) {
    auto timeUs = static_cast<int64_t>(std::llround(frame / frameRate * 1000000.0));
    auto snapshot = _context->session->PrepareFrame(timeUs);
    if (snapshot == nullptr) {
      return false;
    }
    const SVGInstanceLayerSnapshot* layerSnapshot = nullptr;
    for (const auto& candidate : snapshot->layers) {
      if (candidate.source == layer && candidate.instancePath == currentScopePath()) {
        layerSnapshot = &candidate;
        break;
      }
    }
    if (layerSnapshot == nullptr) {
      return false;
    }
    FrameSample sample = {};
    SVGPreparedGlyphCursors glyphCursors = {};
    for (const auto& op : layerSnapshot->draws) {
      if (op.textBlob == nullptr || op.paintSnapshots.size() != op.paints.size()) {
        continue;
      }
      size_t glyphIndex = SVGPreparedEmitter::TakeGlyphOrdinal(op, &glyphCursors);
      for (const auto& run : *op.textBlob) {
        for (size_t index = 0; index < run.glyphCount; ++index, ++glyphIndex) {
          auto transformKey = SVGPreparedEmitter::LeafKey(
              op, glyphIndex, tgfx::VectorPaintSnapshot::Role::Base, layerSnapshot);
          auto matrix = SVGPreparedEmitter::GlyphMatrix(run, index);
          matrix.postConcat(op.matrix);
          sample.transform[transformKey] = {matrix, run.font.getSize()};
          for (size_t paintIndex = 0; paintIndex < op.paintSnapshots.size(); ++paintIndex) {
            const auto& paintSnapshot = op.paintSnapshots[paintIndex];
            auto key =
                SVGPreparedEmitter::LeafKey(op, glyphIndex, paintSnapshot.role, layerSnapshot);
            sample.opacity[key] = paintSnapshot.scopePainterAlpha * paintSnapshot.glyphAlpha;
            if (paintSnapshot.shaderIsSolid) {
              PaintSample paint = {};
              paint.color = SVGPreparedEmitter::ColorString(paintSnapshot.shaderSolidColor);
              paint.alpha = paintSnapshot.shaderSolidColor.alpha;
              paint.width = op.paints[paintIndex].stroke.width;
              paint.stroke = op.paints[paintIndex].style == tgfx::PaintStyle::Stroke;
              sample.paint[key] = std::move(paint);
            }
          }
        }
      }
    }
    samples.push_back(std::move(sample));
  }
  if (samples.empty()) {
    return false;
  }
  for (const auto& entry : samples.front().opacity) {
    double baseline = entry.second;
    bool changed = false;
    std::vector<double> values = {};
    for (const auto& sample : samples) {
      auto iter = sample.opacity.find(entry.first);
      if (iter == sample.opacity.end() || !std::isfinite(iter->second)) {
        return false;
      }
      changed = changed || std::fabs(iter->second - baseline) > 1e-4;
      values.push_back(iter->second);
    }
    if (!changed) {
      continue;
    }
    SVGPreparedLeafOpacityTrack track = {};
    track.timing.durationSeconds = duration / frameRate;
    for (size_t i = 0; i < frames.size(); ++i) {
      track.keyTimes.push_back(std::clamp(frames[i] / duration, 0.0, 1.0));
      track.values.push_back(values[i]);
    }
    variant->opacity[entry.first] = std::move(track);
  }
  for (const auto& entry : samples.front().transform) {
    const auto& baseline = entry.second;
    bool changed = false;
    std::vector<tgfx::Matrix> matrices = {};
    for (const auto& sample : samples) {
      auto iter = sample.transform.find(entry.first);
      if (iter == sample.transform.end()) {
        return false;
      }
      auto matrix = iter->second.matrix;
      if (baseline.fontScale > 0 && iter->second.fontScale > 0) {
        auto ratio = iter->second.fontScale / baseline.fontScale;
        if (std::fabs(ratio - 1.0f) > 1e-6f) {
          auto scale = tgfx::Matrix::MakeScale(ratio, ratio);
          scale.postConcat(matrix);
          matrix = scale;
        }
      }
      changed = changed || matrix != baseline.matrix;
      matrices.push_back(matrix);
    }
    if (!changed) {
      continue;
    }
    SVGPreparedLeafTransformTrack track = {};
    track.timing.durationSeconds = duration / frameRate;
    for (size_t i = 0; i < frames.size(); ++i) {
      track.keyTimes.push_back(std::clamp(frames[i] / duration, 0.0, 1.0));
      track.matrices.push_back(matrices[i]);
    }
    variant->transform[entry.first] = std::move(track);
  }
  for (const auto& entry : samples.front().paint) {
    const auto& baseline = entry.second;
    bool colorChanged = false;
    bool alphaChanged = false;
    bool widthChanged = false;
    std::vector<std::string> colors = {};
    std::vector<double> alphas = {};
    std::vector<double> widths = {};
    for (const auto& sample : samples) {
      auto iter = sample.paint.find(entry.first);
      if (iter == sample.paint.end()) {
        return false;
      }
      colorChanged = colorChanged || iter->second.color != baseline.color;
      widthChanged = widthChanged || std::fabs(iter->second.width - baseline.width) > 1e-4;
      if (std::isfinite(iter->second.alpha) && std::isfinite(baseline.alpha) &&
          std::fabs(iter->second.alpha - baseline.alpha) > 1e-4) {
        alphaChanged = true;
      }
      colors.push_back(iter->second.color);
      alphas.push_back(std::isfinite(iter->second.alpha) ? iter->second.alpha : baseline.alpha);
      widths.push_back(iter->second.width);
    }
    if (!colorChanged && !alphaChanged && !widthChanged) {
      continue;
    }
    SVGPreparedLeafPaintTrack track = {};
    track.timing.durationSeconds = duration / frameRate;
    track.stroke = baseline.stroke;
    track.hasColor = colorChanged;
    track.hasAlpha = alphaChanged;
    track.hasWidth = widthChanged;
    track.colors = std::move(colors);
    track.alphas = std::move(alphas);
    track.strokeWidths = std::move(widths);
    for (size_t i = 0; i < frames.size(); ++i) {
      track.keyTimes.push_back(std::clamp(frames[i] / duration, 0.0, 1.0));
    }
    variant->paint[entry.first] = std::move(track);
  }
  return true;
}

void SVGWriter::writeTextVariants(SVGBuilder& out, const Layer* layer, float alpha) {
  if (_textVariantSegments.empty() || _textVariants.empty()) {
    return;
  }
  const bool bestEffort = !_rejectUnsupported && !_bakeUnsupported;
  for (size_t variantIndex = 0; variantIndex < _textVariants.size(); ++variantIndex) {
    bool visibleAtStart = _textVariantSegments.front().variant == variantIndex;
    out.openElement("g");
    out.addAttribute("visibility", visibleAtStart ? "visible" : "hidden");
    out.closeElementStart();
    if (_textVariantSegments.size() > 1 && !_textVariantPaused) {
      std::vector<std::pair<double, bool>> points = {};
      if (_textVariantLoop == LoopMode::PingPong) {
        for (size_t i = 0; i < _textVariantSegments.size(); ++i) {
          bool visible = _textVariantSegments[i].variant == variantIndex;
          points.push_back({_textVariantSegments[i].start * 0.5, visible});
          points.push_back({1.0 - _textVariantSegments[i].end * 0.5, visible});
        }
        std::sort(points.begin(), points.end());
      } else {
        for (size_t i = 0; i < _textVariantSegments.size(); ++i) {
          points.push_back(
              {_textVariantSegments[i].start, _textVariantSegments[i].variant == variantIndex});
        }
      }
      std::string values;
      std::string keyTimes;
      for (size_t i = 0; i < points.size(); ++i) {
        if (i > 0) {
          values += ';';
          keyTimes += ';';
        }
        values += points[i].second ? "visible" : "hidden";
        keyTimes += FloatToString(static_cast<float>(points[i].first));
      }
      out.openElement("animate");
      out.addAttribute("attributeName", "visibility");
      out.addAttribute("values", values);
      out.addAttribute("keyTimes", keyTimes);
      out.addAttribute("calcMode", "discrete");
      double durationSeconds = _textVariantDurationSeconds;
      if (_textVariantLoop == LoopMode::PingPong) {
        durationSeconds *= 2;
      }
      out.addAttribute("dur", FloatToString(static_cast<float>(durationSeconds)) + "s");
      if (_textVariantLoop != LoopMode::Once) {
        out.addAttribute("repeatCount", "indefinite");
      }
      out.addAttribute("fill", "freeze");
      out.closeElementSelfClosing();
    }
    auto* variantFrame = _textVariants[variantIndex].frame.get();
    auto* variant = &_textVariants[variantIndex];
    auto variantResult =
        writePreparedSnapshot(out, layer, alpha, variantFrame, &variant->opacity,
                              &variant->transform, &variant->paint, LayerPlacement::Background);
    if (variantResult == PreparedWriteResult::Failed ||
        (variantResult == PreparedWriteResult::Unavailable && !bestEffort)) {
      _rejected = true;
      out.closeElement();
      return;
    }
    if (variantResult == PreparedWriteResult::Unavailable) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' dropped a text variant whose prepared resources are unavailable.",
                 "text-variant", SVGDiagnosticAction::Dropped, layer);
      out.closeElement();
      return;
    }
    out.closeElement();
  }
}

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
  std::vector<TextVariantSegment> segments = {};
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
    TextVariantSegment segment = {};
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

const SVGInstanceLayerSnapshot* SVGWriter::scopedSnapshot(const Layer* layer) const {
  if (const auto* snapshot = preparedSnapshot(layer); snapshot != nullptr) {
    return snapshot;
  }
  if (layer == nullptr || _context->initialFrame == nullptr) {
    return nullptr;
  }
  const SVGInstanceLayerSnapshot* found = nullptr;
  for (const auto& candidate : _context->initialFrame->layers) {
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

const SVGInstanceLayerSnapshot* SVGWriter::preparedSnapshot(const Layer* layer) const {
  if (layer == nullptr || _context->initialFrame == nullptr) {
    return nullptr;
  }
  const auto& frame =
      _context->preparedFrame != nullptr ? _context->preparedFrame : _context->initialFrame;
  if (!_currentLayerPath.empty()) {
    const auto* snapshot = frame->LookupLayer(_currentLayerPath);
    return snapshot != nullptr && snapshot->source == layer &&
                   snapshot->instancePath == currentScopePath()
               ? snapshot
               : nullptr;
  }
  return frame->LookupLayer(currentScopePath(), layer);
}

double SVGWriter::layerTransformExtent(const Layer* layer) const {
  tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
  auto* snapshot = preparedSnapshot(layer);
  if (snapshot != nullptr) {
    for (const auto& op : snapshot->draws) {
      if (op.shape == nullptr) {
        continue;
      }
      auto shapeBounds = op.shape->getBounds();
      if (shapeBounds.isEmpty()) {
        continue;
      }
      bounds.join(op.matrix.mapRect(shapeBounds));
    }
  }
  if (bounds.isEmpty() && layer != nullptr) {
    bounds = ToTGFX(layer->layoutBounds());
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

SVGWriter::PreparedWriteResult SVGWriter::writePreparedContents(
    SVGBuilder& out, const Layer* layer, float alpha, LayerPlacement placement,
    const std::vector<SVGGroupTransformStep>* groupSteps) {
  auto* snapshot = preparedSnapshot(layer);
  if (snapshot == nullptr) {
    return PreparedWriteResult::Unavailable;
  }
  std::unordered_map<const Text*, SVGPreparedTextScope> textOffsets = {};
  CollectModifierTextScopes(layer->contents, tgfx::Point::Make(0, 0), false, &textOffsets);
  auto& emitter = ensurePreparedEmitter();
  emitter.setTextOffsets(textOffsets.empty() ? nullptr : &textOffsets);
  emitter.setClipPathContent(_clipPathContent);
  const auto* previousSteps = _preparedGroupSteps;
  _preparedGroupSteps = groupSteps;
  emitter.setGroupTransformSteps(groupSteps);
  const auto& preparedFrame =
      _context->preparedFrame != nullptr ? _context->preparedFrame : _context->initialFrame;
  auto result = writePreparedSnapshot(out, layer, alpha, preparedFrame.get(), &_leafOpacityTracks,
                                      &_leafTransformTracks, &_leafPaintTracks, placement);
  emitter.setGroupTransformSteps(nullptr);
  _preparedGroupSteps = previousSteps;
  emitter.setClipPathContent(false);
  emitter.setTextOffsets(nullptr);
  return result;
}

static bool PreparedDrawHasFiniteSolidPaint(const tgfx::VectorDrawOp& op) {
  if (op.paintSnapshots.size() != 1) {
    return false;
  }
  const auto& snapshot = op.paintSnapshots[0];
  if (!snapshot.shaderIsSolid &&
      snapshot.colorSource.kind != tgfx::VectorColorSnapshot::Kind::Solid) {
    return false;
  }
  const auto color =
      snapshot.shaderIsSolid ? snapshot.shaderSolidColor : snapshot.colorSource.color;
  return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue) &&
         std::isfinite(color.alpha) && std::isfinite(snapshot.colorSource.color.red) &&
         std::isfinite(snapshot.colorSource.color.green) &&
         std::isfinite(snapshot.colorSource.color.blue) &&
         std::isfinite(snapshot.colorSource.color.alpha) &&
         std::isfinite(snapshot.scopePainterAlpha) && std::isfinite(snapshot.glyphAlpha) &&
         std::isfinite(snapshot.overrideWeight);
}

SVGWriter::PreparedWriteResult SVGWriter::writePreparedSnapshot(
    SVGBuilder& out, const Layer* layer, float alpha, const SVGFrameSnapshot* frame,
    const LeafOpacityTracks* opacity, const LeafTransformTracks* transform,
    const LeafPaintTracks* paint, LayerPlacement placement) {
  if (frame == nullptr) {
    return PreparedWriteResult::Unavailable;
  }
  const auto* snapshot = _currentLayerPath.empty() ? frame->LookupLayer(currentScopePath(), layer)
                                                   : frame->LookupLayer(_currentLayerPath);
  if (snapshot == nullptr || snapshot->source != layer ||
      snapshot->instancePath != currentScopePath()) {
    return PreparedWriteResult::Unavailable;
  }
  const auto target = placement == LayerPlacement::Foreground ? tgfx::LayerPlacement::Foreground
                                                              : tgfx::LayerPlacement::Background;
  for (const auto& op : snapshot->draws) {
    for (size_t index = 0; index < op.paintSnapshots.size(); index++) {
      const auto& paintSnapshot = op.paintSnapshots[index];
      if (paintSnapshot.shaderIsSolid ||
          paintSnapshot.colorSource.kind != tgfx::VectorColorSnapshot::Kind::ImagePattern) {
        continue;
      }
      if (index < op.paints.size() && op.paints[index].placement != target) {
        continue;
      }
      const auto& image = paintSnapshot.colorSource.image;
      if (image == nullptr || image->width() <= 0 || image->height() <= 0) {
        // A missing decoded image is a resource loss, not a broken draw contract: the caller applies
        // the static policy, rejecting under PreserveAppearance and dropping this layer's prepared
        // body under BestEffort while the rest of the document keeps exporting.
        addWarning("An effective prepared image pattern has no valid decoded resource.",
                   "image-resource-failed", SVGDiagnosticAction::Dropped, layer);
        return PreparedWriteResult::Unavailable;
      }
    }
  }
  auto& emitter = ensurePreparedEmitter();
  emitter.setAlignmentPrimitiveHost(HasContentAnimation(_animWriter, layer));
  emitter.setFrame(frame);
  emitter.setInstancePath(currentScopePath());
  emitter.setLayerPath(snapshot->layerPath);
  emitter.resetGlyphCursors();
  emitter.setLeafOpacityTracks(opacity != nullptr && !opacity->empty() ? opacity : nullptr);
  emitter.setLeafTransformTracks(transform != nullptr && !transform->empty() ? transform : nullptr);
  emitter.setLeafPaintTracks(paint != nullptr && !paint->empty() ? paint : nullptr);
  _primitiveExclusions.clear();
  std::map<std::pair<const void*, size_t>, size_t> geometryDrawCounts = {};
  for (const auto& op : snapshot->draws) {
    if (!op.paints.empty()) {
      geometryDrawCounts[{op.sourceTag, op.geometryOrdinal}]++;
    }
    bool animatedCopies = false;
    for (const auto& copy : op.copyProvenance) {
      if (copy.sourceTag == nullptr ||
          _authoredSources.count(static_cast<const Node*>(copy.sourceTag)) == 0) {
        continue;
      }
      const auto* node = static_cast<const Node*>(copy.sourceTag);
      if (node->nodeType() == NodeType::Repeater &&
          _animWriter.HasRepeaterCopyAnimates(static_cast<const Repeater*>(node))) {
        animatedCopies = true;
      }
    }
    if (!op.copyProvenance.empty() && !animatedCopies) {
      _primitiveExclusions.insert(op.sourceTag);
    }
  }
  for (const auto& entry : geometryDrawCounts) {
    if (entry.second > 2) {
      _primitiveExclusions.insert(entry.first.first);
    }
  }
  emitter.setPrimitiveExclusions(&_primitiveExclusions);
  bool emitted = false;
  const bool compiledTrackCandidate =
      _preparedGroupSteps == nullptr && HasContentAnimation(_animWriter, layer) &&
      CanUseCompiledTracks(layer->contents) &&
      !HasHostedColorAnimation(_animWriter, layer->contents) && _context->session != nullptr;
  bool useNativeShapeGeometryFastPath = false;
  if (compiledTrackCandidate) {
    ShapeGeometryFastPathRoute route = {};
    InspectShapeGeometryFastPathRoute(_animWriter, layer->contents, &route);
    useNativeShapeGeometryFastPath =
        route.hasFastPath && !route.hasOtherContentAnimation && !route.hasInsetStroke &&
        !HasStructureModifier(layer->contents) && canEmitPreparedContents(layer);
  }
  if (compiledTrackCandidate && !useNativeShapeGeometryFastPath) {
    auto probe = std::make_shared<SVGExportBudget>(_exportOptions.budget);
    std::vector<std::string> trialWarnings = {};
    SVGPreparedTrackPlan plan = {};
    if (CompileSVGPreparedTracks(_context->session.get(), snapshot->layerPath, _exportOptions,
                                 probe, &plan, &trialWarnings)) {
      if (_context->budget != nullptr) {
        for (size_t index = 0; index < static_cast<size_t>(SVGBudgetKind::Count); index++) {
          auto kind = static_cast<SVGBudgetKind>(index);
          if (probe->used(kind) > 0 &&
              !_context->budget->consume(kind, probe->used(kind), snapshot->layerPath, layer)) {
            return PreparedWriteResult::Failed;
          }
        }
      }
      for (const auto& record : plan.records) {
        auto result = emitter.emitCompiledDraw(out, record, alpha, placement);
        if (result == SVGPreparedEmitResult::Failed) {
          return PreparedWriteResult::Failed;
        }
        if (result == SVGPreparedEmitResult::Output) {
          emitted = true;
        }
      }
      if (emitter.failed()) {
        return PreparedWriteResult::Failed;
      }
      return emitted ? PreparedWriteResult::Output : PreparedWriteResult::ValidEmpty;
    }
  }
  if (snapshot->draws.empty() && _context->session != nullptr &&
      HasStructureModifier(layer->contents) && HasContentAnimation(_animWriter, layer)) {
    const int64_t probeTimes[] = {1000000, 500000, 100000, 16667};
    for (auto probeTime : probeTimes) {
      auto probeFrame = _context->session->PrepareProbeFrame(probeTime);
      auto* probeLayer =
          probeFrame == nullptr ? nullptr : probeFrame->LookupLayer(snapshot->layerPath);
      if (probeLayer == nullptr || probeLayer->draws.empty()) {
        continue;
      }
      emitter.setFrame(probeFrame.get());
      emitter.setInstancePath(probeLayer->instancePath);
      emitter.setLayerPath(probeLayer->layerPath);
      _animWriter.SetLayerContext(probeLayer);
      for (const auto& op : probeLayer->draws) {
        if (op.paints.empty() && op.paintSnapshots.empty()) {
          continue;
        }
        auto result = emitter.EmitDraw(out, op, alpha, placement);
        if (result == SVGPreparedEmitResult::Failed) {
          emitter.setFrame(frame);
          emitter.setInstancePath(currentScopePath());
          emitter.setLayerPath(snapshot->layerPath);
          _animWriter.SetLayerContext(snapshot);
          return PreparedWriteResult::Failed;
        }
        if (result == SVGPreparedEmitResult::Output) {
          emitted = true;
        }
      }
      emitter.setFrame(frame);
      emitter.setInstancePath(currentScopePath());
      emitter.setLayerPath(snapshot->layerPath);
      _animWriter.SetLayerContext(snapshot);
      break;
    }
  }
  const bool aggregateTextOutlines =
      _exportOptions.outlineTextAsLayer && _exportOptions.textMode == SVGTextExportMode::Fidelity;
  std::vector<bool> consumedDraws(snapshot->draws.size(), false);
  for (size_t drawIndex = 0; drawIndex < snapshot->draws.size();) {
    if (consumedDraws[drawIndex]) {
      ++drawIndex;
      continue;
    }
    const auto& op = snapshot->draws[drawIndex];
    // An own-geometry draw legitimately carries neither paints nor snapshots. Every painted draw
    // must reach EmitDraw so a missing snapshot fails the 1:1 contract instead of being silently
    // skipped as an empty contribution.
    if (op.paints.empty() && op.paintSnapshots.empty()) {
      ++drawIndex;
      continue;
    }
    if (_exportOptions.textMode == SVGTextExportMode::Native && op.sourceTag != nullptr) {
      const bool fillText = op.textBlob != nullptr && op.shape == nullptr &&
                            op.paints.size() == 1 && op.paintSnapshots.size() == 1 &&
                            op.paints[0].style == tgfx::PaintStyle::Fill;
      const bool stroke = (op.shape != nullptr || op.textBlob != nullptr) &&
                          op.paints.size() == 1 && op.paintSnapshots.size() == 1 &&
                          op.paints[0].style == tgfx::PaintStyle::Stroke &&
                          op.paints[0].pathEffect == nullptr;
      if (fillText || stroke) {
        size_t partnerIndex = snapshot->draws.size();
        for (size_t index = drawIndex + 1; index < snapshot->draws.size(); index++) {
          if (consumedDraws[index]) {
            continue;
          }
          const auto& candidate = snapshot->draws[index];
          if (candidate.sourceTag != op.sourceTag || candidate.runOrdinal != op.runOrdinal ||
              candidate.geometryOrdinal != op.geometryOrdinal) {
            continue;
          }
          if (fillText) {
            if (candidate.paints.size() == 1 && candidate.paintSnapshots.size() == 1 &&
                candidate.paints[0].style == tgfx::PaintStyle::Stroke &&
                candidate.paints[0].pathEffect == nullptr &&
                (candidate.shape != nullptr || candidate.textBlob != nullptr) &&
                (candidate.shape == nullptr || candidate.textBlob == nullptr) &&
                PreparedDrawHasFiniteSolidPaint(op) && PreparedDrawHasFiniteSolidPaint(candidate)) {
              partnerIndex = index;
              break;
            }
          } else if (candidate.textBlob != nullptr && candidate.shape == nullptr &&
                     candidate.paints.size() == 1 && candidate.paintSnapshots.size() == 1 &&
                     candidate.paints[0].style == tgfx::PaintStyle::Fill &&
                     PreparedDrawHasFiniteSolidPaint(op) &&
                     PreparedDrawHasFiniteSolidPaint(candidate)) {
            partnerIndex = index;
            break;
          }
        }
        if (partnerIndex < snapshot->draws.size()) {
          bool handled = false;
          const auto& fillOp = fillText ? op : snapshot->draws[partnerIndex];
          const auto& strokeOp = fillText ? snapshot->draws[partnerIndex] : op;
          auto result =
              emitter.EmitCombinedNativeText(out, fillOp, strokeOp, alpha, placement, &handled);
          if (result == SVGPreparedEmitResult::Failed) {
            return PreparedWriteResult::Failed;
          }
          if (handled) {
            if (result == SVGPreparedEmitResult::Output) {
              emitted = true;
            }
            consumedDraws[partnerIndex] = true;
            ++drawIndex;
            continue;
          }
        }
      }
    }
    if (_exportOptions.textMode == SVGTextExportMode::Native && op.shape != nullptr &&
        op.textBlob == nullptr && op.sourceTag != nullptr && op.paints.size() == 1 &&
        op.paintSnapshots.size() == 1 && op.paints[0].style == tgfx::PaintStyle::Stroke &&
        op.paints[0].strokeAlign != tgfx::StrokeAlign::Center &&
        op.paints[0].pathEffect == nullptr) {
      // SVG strokes are centered, so a non-center glyph stroke reuses the sibling text run to stay
      // aligned with its re-typeset text instead of baking a separate band path.
      const tgfx::VectorDrawOp* siblingText = nullptr;
      for (const auto& candidate : snapshot->draws) {
        if (candidate.textBlob == nullptr || candidate.sourceTag != op.sourceTag ||
            candidate.runOrdinal != op.runOrdinal ||
            candidate.geometryOrdinal != op.geometryOrdinal) {
          continue;
        }
        siblingText = &candidate;
        break;
      }
      if (siblingText != nullptr) {
        tgfx::VectorDrawOp nativeOp = op;
        nativeOp.shape = nullptr;
        nativeOp.textBlob = siblingText->textBlob;
        nativeOp.matrix = siblingText->matrix;
        auto result = emitter.EmitDraw(out, nativeOp, alpha, placement);
        if (result == SVGPreparedEmitResult::Failed) {
          return PreparedWriteResult::Failed;
        }
        if (result == SVGPreparedEmitResult::Output) {
          emitted = true;
        }
        ++drawIndex;
        continue;
      }
    }
    if (aggregateTextOutlines && op.textBlob != nullptr) {
      std::vector<const tgfx::VectorDrawOp*> batch = {};
      batch.push_back(&op);
      size_t batchEnd = drawIndex + 1;
      while (batchEnd < snapshot->draws.size()) {
        const auto& next = snapshot->draws[batchEnd];
        if ((next.paints.empty() && next.paintSnapshots.empty()) || next.textBlob == nullptr) {
          break;
        }
        if (!emitter.sameAggregatedTextOutlinePaint(*batch.front(), next)) {
          break;
        }
        batch.push_back(&next);
        ++batchEnd;
      }
      bool handled = false;
      auto batchResult = emitter.emitAggregatedTextOutlines(out, batch, alpha, placement, &handled);
      if (batchResult == SVGPreparedEmitResult::Failed) {
        return PreparedWriteResult::Failed;
      }
      if (handled) {
        if (batchResult == SVGPreparedEmitResult::Output) {
          emitted = true;
        }
        drawIndex = batchEnd;
        continue;
      }
      for (const auto* fallbackOp : batch) {
        auto result = emitter.EmitDraw(out, *fallbackOp, alpha, placement);
        if (result == SVGPreparedEmitResult::Failed) {
          return PreparedWriteResult::Failed;
        }
        if (result == SVGPreparedEmitResult::Output) {
          emitted = true;
        }
      }
      drawIndex = batchEnd;
      continue;
    }
    auto result = emitter.EmitDraw(out, op, alpha, placement);
    if (result == SVGPreparedEmitResult::Failed) {
      return PreparedWriteResult::Failed;
    }
    if (result == SVGPreparedEmitResult::Output) {
      emitted = true;
    }
    ++drawIndex;
  }
  if (emitter.failed()) {
    return PreparedWriteResult::Failed;
  }
  return emitted ? PreparedWriteResult::Output : PreparedWriteResult::ValidEmpty;
}

const Node* SVGWriter::preparedWrapperNode(const Layer* layer) const {
  if (layer == nullptr) {
    return nullptr;
  }
  const Element* container = nullptr;
  for (const auto* element : layer->contents) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Fill || element->nodeType() == NodeType::Stroke) {
      continue;
    }
    if (container != nullptr) {
      return nullptr;
    }
    container = element;
  }
  if (container == nullptr) {
    return nullptr;
  }
  if (container->nodeType() == NodeType::Text) {
    return _animWriter.HasTextPositionAnimates(container) ? container : nullptr;
  }
  if (container->nodeType() != NodeType::TextBox) {
    return nullptr;
  }
  if (!_animWriter.HasGroupAnimates(static_cast<const Group*>(container))) {
    return nullptr;
  }
  // The prepared draw already carries the static group alpha; only a transform wrapper can
  // normalize that static factor without multiplying it twice.
  return _animWriter.FindBinding(container, "alpha") == nullptr ? container : nullptr;
}

const Group* SVGWriter::preparedGroupTransform(const Layer* layer) const {
  if (layer == nullptr) {
    return nullptr;
  }
  const Group* group = nullptr;
  for (const auto* element : layer->contents) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Fill || element->nodeType() == NodeType::Stroke) {
      continue;
    }
    if (element->nodeType() != NodeType::Group || group != nullptr) {
      return nullptr;
    }
    group = static_cast<const Group*>(element);
  }
  if (group == nullptr || !_animWriter.HasGroupAnimates(group)) {
    return nullptr;
  }
  // Only transform channels are hosted per leaf; alpha keeps the compiled leaf track.
  return _animWriter.FindBinding(group, "alpha") == nullptr ? group : nullptr;
}

SVGWriter::PreparedWriteResult SVGWriter::writeWrappedPreparedContents(SVGBuilder& out,
                                                                       const Layer* layer,
                                                                       float alpha,
                                                                       LayerPlacement placement) {
  if (const auto* group = preparedGroupTransform(layer)) {
    _animWriter.SetTransformExtent(layerTransformExtent(layer));
    std::vector<SVGGroupTransformStep> steps = {{group, Matrix{}}};
    return writePreparedContents(out, layer, alpha, placement, &steps);
  }
  const auto* wrapper = preparedWrapperNode(layer);
  if (wrapper == nullptr) {
    return writePreparedContents(out, layer, alpha, placement);
  }
  out.openElement("g");
  out.closeElementStart();
  size_t hostCount = 0;
  if (wrapper->nodeType() == NodeType::Text) {
    _animWriter.WriteTextPositionAnimates(out, wrapper);
  } else {
    _animWriter.SetTransformExtent(layerTransformExtent(layer));
    Matrix staticMatrix = BuildGroupMatrix(static_cast<const Group*>(wrapper));
    _animWriter.WriteWrapTransformHosts(out, wrapper, Matrix{}, staticMatrix, &hostCount);
  }
  auto result = writePreparedContents(out, layer, alpha, placement);
  for (size_t i = 0; i < hostCount; ++i) {
    out.closeElement();
  }
  out.closeElement();
  return result;
}

static bool ContainsTextDeep(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Text) {
      return true;
    }
    if (element->nodeType() == NodeType::Group &&
        ContainsTextDeep(static_cast<const Group*>(element)->elements)) {
      return true;
    }
    if (element->nodeType() == NodeType::TextBox &&
        !static_cast<const TextBox*>(element)->elements.empty()) {
      return true;
    }
  }
  return false;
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
        if (ContainsTextDeep(static_cast<const Group*>(element)->elements)) {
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
  if (codePoint == 0 || codePoint < 0x20 || codePoint == 0x7F || codePoint > 0xFFFF ||
      codePoint == 0xFFFF) {
    return false;
  }
  if (codePoint >= 0xD800 && codePoint <= 0xDFFF) {
    return false;
  }
  return codePoint < 0xE000 || codePoint > 0xF8FF;
}

// Builds one consistent Unicode -> glyph map for a Font from every reachable authored Text that
// uses it. Multi-run texts align every GlyphRun in order with the authored codepoints, including
// space-only runs; a shaped run may also omit space glyphs and align with non-space codepoints.
// Any conflicting pair, or a codepoint/glyph the BMP cmap cannot encode, discards the whole map
// so callers bake glyph outlines instead of emitting placeholder text.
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

static bool DocumentHasBackdropStyle(const PAGXDocument* document) {
  if (document == nullptr) {
    return false;
  }
  for (const auto* layer : document->layers) {
    if (LayerHasBackdropStyle(layer)) {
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
      !layer->passThroughBackground || !layer->antiAlias || !layer->timelines.empty()) {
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
    if (_animWriter.BindingsFor(style) != nullptr) {
      return false;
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
  if (HasForegroundPainter(layer->contents) || !canEmitPreparedContents(layer)) {
    return false;
  }
  const auto* snapshot = preparedSnapshot(layer);
  if (snapshot == nullptr || snapshot->draws.empty()) {
    return false;
  }
  bool drawsContent = false;
  for (const auto& op : snapshot->draws) {
    if (op.shape == nullptr || op.textBlob != nullptr || !op.matrix.isFinite() ||
        op.matrix.hasPerspective()) {
      return false;
    }
    if (op.paints.empty() && op.paintSnapshots.empty()) {
      continue;
    }
    if (op.paints.empty() || op.paints.size() != op.paintSnapshots.size()) {
      return false;
    }
    for (size_t index = 0; index < op.paints.size(); ++index) {
      if (op.paints[index].blendMode != tgfx::BlendMode::SrcOver ||
          op.paintSnapshots[index].colorSource.kind ==
              tgfx::VectorColorSnapshot::Kind::ImagePattern) {
        return false;
      }
    }
    drawsContent = true;
  }
  return drawsContent;
}

void SVGWriter::writeSoftLightInnerShadowLayer(SVGBuilder& out, const Layer* layer) {
  std::string layerId = layer->id.empty() ? std::string() : _context->uniqueId(layer->id);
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
  if (!layerId.empty()) {
    out.addAttribute("id", layerId);
  }
  std::string transform = BuildLayerTransform(layer);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.closeElementStart();

  out.openElement("g");
  out.addAttribute("id", sourceId);
  out.closeElementStart();
  auto result = writeWrappedPreparedContents(out, layer, 1.0f, LayerPlacement::Background);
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

  if (result == PreparedWriteResult::Failed) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' failed its prepared draw contract.",
               "prepared-draw-failed", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
  } else if (result == PreparedWriteResult::Unavailable) {
    const bool bestEffort = !_rejectUnsupported && !_bakeUnsupported;
    if (bestEffort) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' has no prepared content and its own content is dropped.",
                 "prepared-draw-dropped", SVGDiagnosticAction::Dropped, layer);
    } else {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' has no prepared content under the selected policy.",
                 "prepared-draw-unavailable", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
    }
  }
}

bool SVGWriter::layerUsesViewport(const Layer* layer) const {
  return !_definitionBody && HasExplicitLayerSize(layer);
}

bool SVGWriter::layerNeedsContainer(const Layer* layer, bool scrollRectClip, bool hasScrollOffset,
                                    bool animated) const {
  if (layer == nullptr) {
    return false;
  }
  return !BuildLayerMatrix(layer).isIdentity() || !std::isfinite(layer->alpha) ||
         layer->alpha < 1.0f || !layer->filters.empty() || !layer->styles.empty() ||
         hasValidMask(layer) || layer->blendMode != BlendMode::Normal || scrollRectClip ||
         hasScrollOffset || animated || !layer->antiAlias || !layer->passThroughBackground ||
         layer->composition != nullptr || layerUsesViewport(layer) ||
         (!layer->id.empty() && HasContentAnimation(_animWriter, layer));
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
  if (resolvedPath.empty() && _context->initialFrame != nullptr) {
    const auto* snapshot = _context->initialFrame->LookupLayer(currentScopePath(), layer);
    if (snapshot != nullptr) {
      resolvedPath = snapshot->layerPath;
    }
  }
  SVGLayerPathScope activePath(&_currentLayerPath, resolvedPath);
  if (_context->initialFrame != nullptr) {
    // Resolve the exact actual copy. Looking up by scope and source pointer would collapse
    // repeated instances of the same authored layer onto one binding.
    const auto* snapshot = resolvedPath.empty()
                               ? _context->initialFrame->LookupLayer(currentScopePath(), layer)
                               : _context->initialFrame->LookupLayer(resolvedPath);
    _animWriter.SetLayerContext(snapshot);
  }
  // A closed composite patch replaces the source prefix at this exact document position, so the
  // anchor layer and every fully consumed layer must not emit their source content again.
  bool compositePartial = false;
  if (!resolvedPath.empty()) {
    auto use = _compositeLayerUses.find(resolvedPath);
    if (use != _compositeLayerUses.end()) {
      writeCompositePatch(out, use->second.patch, resolvedPath);
      if (use->second.fullyConsumed) {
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
  bool subtreeAnimated = animated || HasNodeAnimation(_animWriter, layer);
  if (!layer->visible && !animated) {
    return;
  }
  _filterVariants.clear();
  _filterVariantSegments.clear();
  if (hasStructuralFilterAnimation(layer) && !buildFilterVariants(layer)) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has an animated shadow structure that cannot be represented.",
               "shadow-structure", SVGDiagnosticAction::Rejected, layer);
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
  // excludeChildEffects selects a style input that excludes the children's own effects. Building
  // that independent input in SVG would require re-recording a partial subtree, so the layer is
  // baked with the renderer tree, which already applies the flag exactly. Backdrop-consuming
  // styles (glass, background blur) have no vector form at all, so they keep the bake even when
  // no descendant owns an effect.
  bool exactStyleBake = !compositePartial && LayerHasExcludeChildEffectsStyle(layer) &&
                        (LayerHasBackdropStyle(layer) || LayerContentsHaveEffects(layer));
  if (exactStyleBake) {
    if (_rejectUnsupported || animated) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' uses excludeChildEffects and cannot be represented as vector or frozen.",
                 "style-exclude-child-effects", SVGDiagnosticAction::Rejected);
      _rejected = true;
      return;
    }
    if (_bakeUnsupported) {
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

  // BestEffort may freeze a layer whose prepared chain is unavailable, but an authored animation
  // must never be frozen into a single frame and text tracks keep their own prepared sampling.
  const bool bestEffort = !_rejectUnsupported && !_bakeUnsupported;
  const bool hasForeground = layer->composition == nullptr && HasForegroundPainter(layer->contents);
  const bool textTrackHandled =
      !hasForeground && (hasDiscreteTextAnimation(layer) || hasTextAnimation(layer));
  if (bestEffort && !compositePartial && !subtreeAnimated && !textTrackHandled &&
      layer->composition == nullptr && !canEmitPreparedContents(layer)) {
    auto result = rasterizeLayerAsImage(out, layer);
    if (result == RasterizeResult::Failed) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' has no prepared content and cannot be frozen; the layer is dropped.",
                 "prepared-draw-dropped", SVGDiagnosticAction::Dropped, layer);
      return;
    }
    if (result == RasterizeResult::Baked) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' has no prepared content and was frozen into a bitmap.",
                 "prepared-draw-frozen", SVGDiagnosticAction::Frozen, layer);
    }
    return;
  }

  // A scrollRect only needs a clip when the prepared content actually extends past it. An
  // in-bounds envelope is a no-op clip and is omitted, matching the appearance-only output of
  // design tools. The offset still needs a wrapper when the scroll origin is not zero.
  if (!compositePartial && isSoftLightInnerShadowLayer(layer)) {
    writeSoftLightInnerShadowLayer(out, layer);
    return;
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
                               layer->id.empty() ? std::string() : _context->uniqueId(layer->id));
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
  if (!_filterVariants.empty()) {
    filterId = _filterVariants.front().id;
  } else if (!layer->filters.empty() || !layer->styles.empty()) {
    const bool hasTextureFilter =
        std::any_of(layer->filters.begin(), layer->filters.end(), IsTextureFilterNode);
    // TextureFilter uses the legacy primitive emitter, whose feTurbulence approximation is a
    // vector output and must not be rejected by the native effect planner.
    if (hasTextureFilter ||
        writeNativeEffectDefs(layer, &filterId) == EffectDefsResult::Unavailable) {
      filterId = writeFilterAndStyleDefs(layer->filters, layer->styles, layer);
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
  bool needsInnerWrapper =
      hasMask && (!BuildLayerTransform(layer).empty() || scrollRectClip || transformAnimated ||
                  !filterId.empty());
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
  const bool bestEffort = !_rejectUnsupported && !_bakeUnsupported;
  // PAGX placement: Fill/Stroke with placement="foreground" paint AFTER child layers and
  // composition layers, so they overlay child content. Mirror HTMLWriter::writeLayerInner's
  // two-pass dispatch (Background → children → Foreground) so the SVG output matches the
  // PAGX renderer and the HTML preview. The check recurses through Group / TextBox containers
  // so a foreground painter buried inside a nested Group still triggers the second pass — the
  // shallow flat-list scan would otherwise leave it suppressed by both passes' filters.
  // The renderer draws a layer's composition INSTEAD of its vector contents (LayerBuilder picks
  // one or the other), so emitting both would paint the authored content on top of the composition.
  bool hasComposition = layer->composition != nullptr;
  bool hasForeground = !hasComposition && HasForegroundPainter(layer->contents);

  bool preparedContent = false;
  bool contentWritten = false;
  if (!hasComposition && !suppressOwnBackground) {
    if (!hasForeground && hasDiscreteTextAnimation(layer)) {
      if (!buildTextVariants(layer)) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' has a discrete text animation that cannot be represented.",
                   "text-variant", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      writeTextVariants(out, layer, perChildAlpha);
      if (_rejected) {
        return;
      }
      contentWritten = true;
    } else if (!hasForeground && hasTextAnimation(layer)) {
      if (!buildTextTracks(layer)) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' has an animated text property that cannot be sampled.",
                   "text-animation-track", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      auto textResult =
          writePreparedContents(out, layer, perChildAlpha, LayerPlacement::Background);
      if (textResult == PreparedWriteResult::Failed ||
          (textResult == PreparedWriteResult::Unavailable && !bestEffort)) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' failed prepared text emission.",
                   "text-animation-track", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      if (textResult == PreparedWriteResult::Unavailable) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' dropped its animated text whose prepared resources are unavailable.",
                   "text-animation-track", SVGDiagnosticAction::Dropped, layer);
      }
      contentWritten = true;
    } else if (canEmitPreparedContents(layer)) {
      auto preparedResult =
          writeWrappedPreparedContents(out, layer, perChildAlpha, LayerPlacement::Background);
      if (preparedResult == PreparedWriteResult::Failed) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' failed its prepared draw contract.",
                   "prepared-draw-failed", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      preparedContent = preparedResult != PreparedWriteResult::Unavailable;
      contentWritten = preparedContent;
    }
    if (!contentWritten) {
      if (!bestEffort) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' has no prepared content under the selected policy.",
                   "prepared-draw-unavailable", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      // BestEffort never reinterprets authored nodes: content the prepared chain cannot serve is
      // dropped with the loss reported.
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' has no prepared content and its own content is dropped.",
                 "prepared-draw-dropped", SVGDiagnosticAction::Dropped, layer);
    }
  }
  if (hasComposition) {
    // A Composition instance owns its own animation scope; the scope key must match the path the
    // session generated so per-instance bindings and prepared draws resolve to the copy being
    // written. The scope is pushed even without timelines so instance lookups stay correct.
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
        out.addAttribute("opacity", FloatToString(perChildAlpha));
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
    // The mask layer is authored as an invisible child of the layer it masks (the PAGX / HTML
    // importer attaches the rebuilt mask this way). It defines the clip shape, not visible content:
    // its geometry is already emitted into the <mask> / <clipPath> def via writeLayerOuterAttributes
    // and referenced by the wrapping <g>. Emitting it again here as a normal child would paint the
    // mask's own fill (e.g. a solid rounded rect) on top of the masked content as an opaque patch.
    // The node stays in `children` because the mask-def writers and the tgfx bake path both need it.
    if (isMaskOwner(child)) {
      continue;
    }
    std::string childPath =
        layerPath.empty() ? std::string() : layerPath + "/layer[" + std::to_string(index) + "]";
    if (perChildAlpha < 1.0f) {
      out.openElement("g");
      out.addAttribute("opacity", FloatToString(perChildAlpha));
      out.closeElementStart();
      writeLayer(out, child, childPath);
      out.closeElement();
    } else {
      writeLayer(out, child, childPath);
    }
  }
  if (hasForeground) {
    bool foregroundWritten = false;
    if (preparedContent) {
      auto foregroundResult =
          writeWrappedPreparedContents(out, layer, perChildAlpha, LayerPlacement::Foreground);
      if (foregroundResult == PreparedWriteResult::Failed) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' failed its prepared foreground draw contract.",
                   "prepared-draw-failed", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      foregroundWritten = foregroundResult != PreparedWriteResult::Unavailable;
    }
    if (!foregroundWritten) {
      if (!bestEffort) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' has no prepared foreground under the selected policy.",
                   "prepared-draw-unavailable", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' has no prepared foreground and its foreground is dropped.",
                 "prepared-draw-dropped", SVGDiagnosticAction::Dropped, layer);
    }
  }
}

void SVGWriter::writeLayerOuterAttributes(SVGBuilder& out, const Layer* layer) {
  if (!layer->id.empty()) {
    // A composition inlined twice repeats the same layer id; uniquify so the DOM stays valid and a
    // mask / filter reference cannot bind to the wrong instance.
    out.addAttribute("id", _context->uniqueId(layer->id));
  }

  if (layer->alpha < 1.0f && (layer->groupOpacity || needsLayerIsolation(layer))) {
    out.addAttribute("opacity", FloatToString(layer->alpha));
  } else if (_animWriter.HasAlphaAnimation(layer)) {
    // Animated alpha always takes the group form, so the static value becomes the SMIL baseline.
    out.addAttribute("opacity", FloatToString(layer->alpha));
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
      out.addAttribute("clip-path", "url(#" + clipId + ")");
    } else {
      // Alpha and Luminance masking use <mask> which supports the alpha channel. A contour mask
      // with any stroke also needs it, because its ring lies outside the fill area.
      auto maskType = layer->maskType == MaskType::Contour ? MaskType::Alpha : layer->maskType;
      auto maskId = writeMaskDef(layer->mask, layer, maskType);
      out.addAttribute("mask", "url(#" + maskId + ")");
    }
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
  // the layer matrix. The clip is omitted when the prepared content is already
  // inside the viewport, because a no-op clip cannot change any pixel.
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
  result.exportAnimation = ReadExportOption(options, offsetof(SVGExportOptions, exportAnimation),
                                            result.exportAnimation);
  result.includeProvenance = ReadExportOption(options,
                                              offsetof(SVGExportOptions, includeProvenance),
                                              result.includeProvenance);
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
  SVGPreparedDrawIdentityParts parts = {};
  parts.layerPath = "root/layer[" + std::to_string(layerIndex) + "]";
  parts.sourcePath = "/element[0]";
  parts.painterPath = "/element[2]";
  SVGProvenanceOriginRef origin = {};
  origin.path = "/element[0]";
  parts.origins.push_back(origin);
  return FormatSVGPreparedDrawIdentity(parts);
}

static void WriteNativeTrimReveal(SVGBuilder& body, const PAGXDocument& doc,
                                  const SVGExportOptions& options, SVGNativeTrimPlan* plan) {
  const std::string length = FloatToString(plan->measuredLength);
  body.openElement("path");
  body.addRequiredAttribute("d", plan->pathData);
  body.addAttribute("fill", "none");
  body.addAttribute("stroke", ColorToSVGString(plan->strokeColor));
  body.addRequiredAttribute("stroke-width", plan->strokeWidth);
  body.addAttribute("stroke-linecap", "butt");
  body.addAttribute("stroke-linejoin", "miter");
  body.addAttribute("stroke-dasharray", length + " " + length);
  body.addAttribute("stroke-dashoffset", length);
  if (options.includeProvenance) {
    plan->provenanceDrawId = NativeTrimProvenanceDrawId(doc);
    body.addRequiredAttribute("data-pagx-draw-id", plan->provenanceDrawId);
  }
  body.closeElementStart();
  body.openElement("animate");
  body.addAttribute("attributeName", "stroke-dashoffset");
  body.addAttribute("values", length + ";0");
  body.addAttribute("keyTimes", "0;1");
  body.addAttribute("begin", "0s");
  body.addAttribute("dur", FormatMicroseconds(plan->durationUs));
  body.addAttribute("calcMode", "linear");
  body.addAttribute("fill", "freeze");
  body.closeElementSelfClosing();
  body.openElement("set");
  body.addAttribute("attributeName", "stroke-dasharray");
  body.addAttribute("to", "none");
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
  // can never shadow a name the document already uses.
  for (const auto& node : doc.nodes) {
    if (node != nullptr && !node->id.empty()) {
      context.reservedIds.insert(node->id);
    }
  }
  auto layoutContext = std::make_unique<LayoutContext>(effectiveFontConfig);

  // Pre-pass: resolve every active AnimationTimeline into per-node channel bindings. The writer
  // consults the plan at each emission point to inject SMIL children, so a document without
  // animations produces exactly the same output as before.
  context.session = SVGExportSession::Make(&doc, normalized, warnings, sharedBudget);
  if (context.session == nullptr) {
    return {};
  }
  context.initialFrame = context.session->PrepareFrame(0);
  if (context.initialFrame == nullptr) {
    return {};
  }
  const auto* animationPlan = context.session->animationPlan();
  context.preparedFrame = context.initialFrame;
  if (animationPlan != nullptr) {
    bool animatedCopies = false;
    for (const auto& node : doc.nodes) {
      if (node == nullptr || node->nodeType() != NodeType::Repeater) {
        continue;
      }
      const auto* repeater = static_cast<const Repeater*>(node.get());
      animatedCopies =
          animatedCopies || animationPlan->MaxRepeaterCopies("root", repeater) > repeater->copies;
    }
    if (animatedCopies) {
      auto structure = context.session->PrepareFrame(0, 1, true);
      if (structure != nullptr) {
        context.preparedFrame = structure;
      }
    }
  }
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
  const bool hasBackdropStyles = DocumentHasBackdropStyle(&doc);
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
    // The font encoder consumes image resources through the same session cache as body emission.
    ScopedImageResourceCache woff2Resources(context.session->imageResourceCache(), nullptr, &doc);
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

  // Every replacement is rendered before body output, so a failed plan never leaves a
  // half-consumed layer in the emitted document.
  if (hasBackdropStyles && normalized.staticPolicy == SVGStaticExportPolicy::PreserveAppearance &&
      !writer.prepareClosedCompositeBakes() && writer.rejected()) {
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
  if (writer.rejected()) {
    // A rejected track or budget must name its cause; an empty document without a reason leaves
    // the caller unable to distinguish invalid input from an unsupported output.
    const auto failureReason = writer.rejectionReason();
    if (warnings != nullptr && !failureReason.empty()) {
      warnings->push_back("root: " + failureReason);
    }
    if (normalized.diagnostics != nullptr && !failureReason.empty()) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = "animation-rejected";
      diagnostic.channelOrOutput = "animation";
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
