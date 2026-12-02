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
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGCompositePlan.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGEffectEmitter.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/svg/SVGPreparedTrackCompiler.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/types/Rect.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextPaintUtils.h"
#include "pagx/utils/TextPathUtils.h"
#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/PathEffect.h"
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

static std::vector<float> BuildStrokeDashPattern(const Stroke* stroke);

// SVGBuilder is provided by pagx/xml/XMLBuilder.h (aliased above as SVGBuilder = XMLBuilder)

// Shared empty path for the animated-Group chain, used as the default so callers that never enter a
// Group do not have to build one.
static const std::vector<SVGGroupTransformStep>& EmptyGroupPath() {
  static const std::vector<SVGGroupTransformStep> empty = {};
  return empty;
}

//==============================================================================
// Utility types and static helpers
//==============================================================================

// Appends a CSS inline-style entry "name:value;" to the given style string.
// Centralizes the colon/semicolon punctuation so call sites stay free of literal
// separators and the property/value pair is the only thing the reader has to look at.
static void AppendStyleEntry(std::string& style, const char* name, const std::string& value) {
  style += name;
  style += ':';
  style += value;
  style += ';';
}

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

// Emits a CSS color(display-p3 ...) value. Only used when the color source has
// Display P3 color space values; sRGB colors use the standard #RRGGBB format.
static std::string ColorToDisplayP3String(const Color& color) {
  float channels[3] = {color.red, color.green, color.blue};
  return "color(display-p3 " + JoinFloats(channels, 3, ' ') + ")";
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

// mix-blend-mode CSS fragment appended to the inline style string when a blend mode
// other than Normal is present on a Fill or Stroke. No-op for Normal.
static void AppendBlendModeStyle(std::string& styleStr, BlendMode mode) {
  if (mode == BlendMode::Normal) {
    return;
  }
  auto blendStr = BlendModeToSVGString(mode);
  if (!blendStr) {
    return;
  }
  AppendStyleEntry(styleStr, "mix-blend-mode", blendStr);
}

// Appends Display P3 color via CSS color() function when the color source has
// ColorSpace::DisplayP3. P3 colors are written conditionally based on the color space
// of each individual color source, not controlled by a global export option.
// The sRGB fallback is written first, followed by the P3 override, so browsers that
// don't support color() gracefully degrade to sRGB.
static void AppendP3ColorStyle(std::string& styleStr, const char* property,
                               const ColorSource* colorSource, const std::string& srgbHex,
                               float effectiveAlpha) {
  if (!colorSource || colorSource->nodeType() != NodeType::SolidColor) {
    return;
  }
  auto solid = static_cast<const SolidColor*>(colorSource);
  if (solid->color.colorSpace != ColorSpace::DisplayP3) {
    return;
  }
  AppendStyleEntry(styleStr, property, srgbHex);
  AppendStyleEntry(styleStr, property, ColorToDisplayP3String(solid->color));
  std::string opacityProp = property;
  opacityProp += "-opacity";
  AppendStyleEntry(styleStr, opacityProp.c_str(), FloatToString(effectiveAlpha));
}

static void AppendRawP3ColorStyle(std::string& styleStr, const char* property, const Color& color,
                                  const std::string& srgbHex, float opacity) {
  if (color.colorSpace != ColorSpace::DisplayP3) {
    return;
  }
  AppendStyleEntry(styleStr, property, srgbHex);
  AppendStyleEntry(styleStr, property, ColorToDisplayP3String(color));
  std::string opacityProp = property;
  opacityProp += "-opacity";
  AppendStyleEntry(styleStr, opacityProp.c_str(), FloatToString(opacity));
}

// Emits a pure-color paint for a TextModifier overlay. The color's alpha is already folded into
// `opacity`; the overlay itself always uses SrcOver, so no blend-mode style is written.
static void ApplyOverlayPaintColor(SVGBuilder& out, const char* property, const Color& color,
                                   float opacity, std::string* p3Style) {
  std::string hex = ColorToSVGString(color);
  out.addAttribute(property, hex);
  if (opacity < 1.0f) {
    std::string opacityProp = property;
    opacityProp += "-opacity";
    out.addAttribute(opacityProp.c_str(), FloatToString(opacity));
  }
  if (p3Style != nullptr) {
    AppendRawP3ColorStyle(*p3Style, property, color, hex, opacity);
  }
}

static void ApplyStrokeShapeAttributes(SVGBuilder& out, const Stroke* stroke) {
  if (stroke->width != 1.0f) {
    out.addAttribute("stroke-width", FloatToString(stroke->width));
  }
  if (stroke->cap == LineCap::Round) {
    out.addAttribute("stroke-linecap", "round");
  } else if (stroke->cap == LineCap::Square) {
    out.addAttribute("stroke-linecap", "square");
  }
  if (stroke->join == LineJoin::Round) {
    out.addAttribute("stroke-linejoin", "round");
  } else if (stroke->join == LineJoin::Bevel) {
    out.addAttribute("stroke-linejoin", "bevel");
  }
  if (stroke->join == LineJoin::Miter && stroke->miterLimit != 4.0f) {
    out.addAttribute("stroke-miterlimit", FloatToString(stroke->miterLimit));
  }
  if (!stroke->dashes.empty()) {
    auto dashes = BuildStrokeDashPattern(stroke);
    if (!dashes.empty()) {
      out.addAttribute("stroke-dasharray", JoinFloats(dashes.data(), dashes.size(), ','));
    }
  }
  if (stroke->dashOffset != 0.0f) {
    out.addAttribute("stroke-dashoffset", FloatToString(stroke->dashOffset));
  }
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

// Returns true when the painter's color source is a gradient (of any kind).
// A gradient cannot be applied to a <g> that wraps multiple child <path>s while
// each path carries its own transform: SVG resolves both objectBoundingBox and
// userSpaceOnUse gradients in each referencing element's own coordinate space,
// so every glyph re-fits the gradient to itself. The transform must therefore
// be baked into the path data so all glyphs share one coordinate space — this
// is required regardless of fitsToGeometry (true also needs the run bounds baked
// into gradientTransform; false just needs the consistent coordinate space).
static bool IsGradientSource(const ColorSource* source) {
  if (source == nullptr) {
    return false;
  }
  switch (source->nodeType()) {
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
      return true;
    default:
      return false;
  }
}

// Returns true when `family` matches the unquoted CSS <custom-ident> grammar: ASCII letters,
// digits, hyphen, underscore, with the first character being a letter or underscore. Such
// identifiers can be emitted directly as `font-family="<name>"` without quotes; anything else
// must be wrapped in quotes and CSS-escaped to keep the SVG attribute well-formed.
static bool IsCssCustomIdent(const std::string& family) {
  if (family.empty()) {
    return false;
  }
  auto first = static_cast<unsigned char>(family[0]);
  if (!(std::isalpha(first) || first == '_')) {
    return false;
  }
  for (size_t i = 1; i < family.size(); ++i) {
    auto c = static_cast<unsigned char>(family[i]);
    if (!(std::isalnum(c) || c == '-' || c == '_')) {
      return false;
    }
  }
  return true;
}

// Wraps `family` in single quotes when needed so it can safely sit inside an SVG attribute.
// Unquoted CSS <custom-ident> values (the WOFF2 generator's "pagx-font-<id>" pattern matches
// this) avoid the XMLBuilder turning `'` into `&apos;`, which Inkscape / Preview / older SVG
// libs sometimes choke on. Anything else gets EscapeCssFontFamily so a hostile or accidental
// special character cannot break out of the attribute context.
static std::string QuoteFontFamilyIfNeeded(const std::string& family) {
  if (IsCssCustomIdent(family)) {
    return family;
  }
  return "'" + EscapeCssFontFamily(family) + "'";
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

// Rejects a singular matrix instead of substituting identity, so callers can report the failure.
static bool TryInvertAffineMatrix(const Matrix& matrix, Matrix* result) {
  double determinant =
      static_cast<double>(matrix.a) * matrix.d - static_cast<double>(matrix.b) * matrix.c;
  if (determinant == 0 || !std::isfinite(determinant)) {
    return false;
  }
  double inverse = 1 / determinant;
  result->a = static_cast<float>(matrix.d * inverse);
  result->b = static_cast<float>(-matrix.b * inverse);
  result->c = static_cast<float>(-matrix.c * inverse);
  result->d = static_cast<float>(matrix.a * inverse);
  result->tx = -(result->a * matrix.tx + result->c * matrix.ty);
  result->ty = -(result->b * matrix.tx + result->d * matrix.ty);
  return std::isfinite(result->a) && std::isfinite(result->b) && std::isfinite(result->c) &&
         std::isfinite(result->d) && std::isfinite(result->tx) && std::isfinite(result->ty);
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

  // Returns an id derived from `desired`, suffixing it when the name is already taken. The first
  // occurrence of an author id keeps its name; a second instance of the same composition, which
  // inlines the same layer id again, gets `id_1`, `id_2` and so on.
  std::string uniqueId(const std::string& desired) {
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

  // Ids the document already claims, collected once before any output is written.
  std::unordered_set<std::string> reservedIds = {};
  // Ids already emitted in this document.
  std::unordered_set<std::string> usedIds = {};

  // Font* → Woff2FontResult mapping. Populated by SVGExporter::ToSVG's pre-processing pass for
  // every embedded vector Font resource. emitGeometryWithFs checks this mapping to decide whether
  // to render Text via the WOFF2 <text> path or fall back to the SVG <path> outline path.
  // The relativeUrl field stores a `data:font/woff2;base64,...` URI so each SVG is self-contained.
  // `woff2FontOrder` records the registration order so @font-face rules are emitted
  // deterministically across runs — iterating the unordered_map directly would expose pointer-hash
  // ordering which varies with ASLR and breaks byte-stable SVG diffs.
  std::unordered_map<const Font*, Woff2FontResult> woff2Fonts = {};
  std::vector<const Font*> woff2FontOrder = {};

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

// Collects the prepared draws of a vector layer so the writer can emit authored shapes with the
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

// Active Repeater copy whose per-copy occupancy/alpha is emitted as opacity tracks.
struct RepeaterCopyContext {
  const Repeater* repeater = nullptr;
  size_t copyIndex = 0;
  float factor = 1.0f;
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

  Rect _gradientUserSpaceBounds = {};

  // Animated Group chain for the geometry element currently being emitted, set by
  // emitGeometryWithFs around the dispatch. Animated Group transforms are pushed down to the
  // element because the deferred painter scope cannot host a wrapper <g>.
  const std::vector<SVGGroupTransformStep>* _pendingGroupSteps = nullptr;
  // Group pose steps consumed by prepared leaves instead of a second authored walk.
  const std::vector<SVGGroupTransformStep>* _preparedGroupSteps = nullptr;
  Matrix _pendingStaticTransform = {};
  const Element* _pendingGeometry = nullptr;

  // Set by writePath when the emitted <path> carries its own point animation. The d track uses
  // the same static renderPosition / renderScale the static writer bakes into the geometry.
  const Path* _pendingPathAnimatedData = nullptr;
  Point _pendingPathRenderPosition = {};
  float _pendingPathRenderScale = 1.0f;
  // Set when the emitted Path is the direct bake of a Polystar whose roundness track can be
  // re-emitted as a d animation.
  const Polystar* _pendingPolystarAnimated = nullptr;
  // Scope list each resolved element came from, so an animated source can be re-resolved per
  // frame by the animation writer.
  std::unordered_map<const Element*, const std::vector<Element*>*> _elementScopes = {};
  SVGSampledDataTrack _pendingBakedTrack = {};

  // Active pre-built Repeater copy; painters inside it carry per-copy opacity tracks.
  const RepeaterCopyContext* _pendingRepeaterCopy = nullptr;
  SVGShadowOverrides* _shadowOverrides = nullptr;
  float _pendingFillBaseAlpha = 1.0f;
  float _pendingStrokeBaseAlpha = 1.0f;

  // Total transform applied to the mask layer body while a <mask> / <clipPath> def is being
  // written. Set by writeMaskOrClipDef so the content writers do not have to recompute it.
  Matrix _maskContentTransform = {};

  // Actual mask layer copy selected through the owner's runtime mask link. Using it keeps a shared
  // or cross-parent mask bound to the exact prepared draws the renderer consumes.
  const SVGInstanceLayerSnapshot* _maskBodySnapshot = nullptr;

  // True while emitting a <clipPath> body. Inside <clipPath> the inside/outside test is driven by
  // clip-rule, not fill-rule, so the even-odd flag has to be written under a different name.
  bool _clipPathContent = false;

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

  std::vector<Element*> resolveIfEnabled(const std::vector<Element*>& elements) {
    // Modifiers are always resolved. Skipping them does not keep the content editable: Polystar,
    // TrimPath and Repeater have no SVG counterpart, so the shapes simply disappear from the
    // output. A wrong picture is worse than a baked one.
    applyRepeaterCopiesOverrides(elements);
    std::vector<Element*> resolved = _resolver.resolve(elements);
    if (_resolver.status() == ResolveStatus::Failed) {
      // An empty result is indistinguishable from a valid empty scope; a failed resolution must
      // stop the export instead of silently dropping the authored content.
      addWarning("modifier resolution failed; the layer has no complete vector output.",
                 "modifier-resolve-failed", SVGDiagnosticAction::Rejected);
      _rejected = true;
      return {};
    }
    for (auto* element : resolved) {
      _elementScopes[element] = &elements;
    }
    reportBakedAnimates(elements, resolved);
    return resolved;
  }

  /**
   * Pre-builds every copy an animated `copies` track can reach, so the writer can hide the
   * inactive ones with opacity steps instead of rebuilding the scope.
   */
  void applyRepeaterCopiesOverrides(const std::vector<Element*>& elements) {
    for (auto* element : elements) {
      if (element == nullptr || element->nodeType() != NodeType::Repeater) {
        continue;
      }
      auto* repeater = static_cast<const Repeater*>(element);
      if (!_animWriter.HasRepeaterCopiesAnimates(repeater)) {
        continue;
      }
      float maxCopies = _animWriter.MaxRepeaterCopies(repeater);
      if (maxCopies < 0.0f) {
        addWarning("Repeater '" + repeater->id +
                       "' animates copies outside the supported non-negative range.",
                   "repeater-copies", SVGDiagnosticAction::Rejected);
        _rejected = true;
        continue;
      }
      _resolver.setRepeaterCopiesOverride(repeater, maxCopies);
    }
  }

  // A path modifier replaces the authored element with baked geometry, so any animation bound to
  // the original node has no host left. Report the loss instead of silently emitting static
  // geometry, which would freeze the animation without a diagnostic.
  void reportBakedAnimates(const std::vector<Element*>& originals,
                           const std::vector<Element*>& resolved) {
    auto* plan = _animWriter.plan();
    if (plan == nullptr) {
      return;
    }
    for (auto* element : originals) {
      if (element == nullptr) {
        continue;
      }
      auto* bindings = plan->BindingsFor(element);
      if (bindings == nullptr || bindings->empty()) {
        continue;
      }
      bool kept = false;
      for (auto* candidate : resolved) {
        if (candidate == element) {
          kept = true;
          break;
        }
      }
      // A bake keeps a source mapping, which lets writePath re-emit the animation as a d track
      // even though the authored node is gone. This covers Polystar directly and Rectangle /
      // Ellipse / Path re-baked through their modifier chain.
      bool reemittable = _animWriter.HasPolystarDataAnimates(element) ||
                         _animWriter.HasBakedShapeAnimates(element);
      if (!kept && reemittable) {
        for (auto* candidate : resolved) {
          if (candidate == nullptr || candidate->nodeType() != NodeType::Path) {
            continue;
          }
          if (_resolver.sourceOf(candidate) == element) {
            kept = true;
            break;
          }
          auto merged = _resolver.sourcesOf(candidate);
          if (merged.size() > 1 &&
              std::find(merged.begin(), merged.end(), element) != merged.end()) {
            kept = true;
            break;
          }
        }
      }
      // A Group / TextBox clone keeps the authored node's structural channels; the writer resolves
      // the clone back through sourceOf() when it queries bindings.
      if (!kept &&
          (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox)) {
        for (auto* candidate : resolved) {
          if (_resolver.sourceOf(candidate) == element) {
            kept = true;
            break;
          }
        }
      }
      // An animated TrimPath / RoundCorner is consumed by the re-baked `d` track of the shape it
      // modifies.
      if (!kept && _animWriter.CanBakeModifier(element)) {
        kept = true;
      }
      // An animated Repeater channel is consumed by the pre-built copy transform / opacity tracks.
      if (!kept && element->nodeType() == NodeType::Repeater &&
          _animWriter.HasRepeaterCopyAnimates(static_cast<const Repeater*>(element))) {
        kept = true;
      }
      if (kept) {
        continue;
      }
      addWarning("animation channels on <" + std::string(NodeTypeName(element->nodeType())) +
                     "> '" + element->id +
                     "' are dropped: a path modifier bakes this element into new geometry.",
                 "animation-rejected");
      _rejected = _rejected || _rejectUnsupported || _animationStrict;
    }
  }

  const LayerBuildResult& ensureBuildResult();

  // Bakes one isolated layer into a PNG. ValidEmpty is a successful no-contribution, while Failed
  // means the requested bake could not be produced at all and PreserveAppearance must reject.
  enum class RasterizeResult { Baked, ValidEmpty, Failed };

  RasterizeResult rasterizeLayerAsImage(SVGBuilder& out, const Layer* layer);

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
  // Unavailable means the prepared snapshot or resource cannot serve this layer and the caller may
  // use the authored path; Failed is a contract, budget or serialization failure that must reject.
  enum class PreparedWriteResult { Output, ValidEmpty, Unavailable, Failed };

  // True when the layer's prepared draws can be emitted for both placements: only geometry and
  // painters, no content-level animation, and every image pattern resolvable from its own bytes.
  bool canEmitPreparedContents(const Layer* layer) const;

  // Emits the layer contents by pairing every prepared draw in placement with its authored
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
  // Resolves a layer that is not the one currently being written, such as a mask body or a shared
  // mask layer, to its single actual copy in the active scope.
  const SVGInstanceLayerSnapshot* scopedSnapshot(const Layer* layer) const;

  /** Returns the geometry radius a layer transform error acts on, in document pixels. */
  double layerTransformExtent(const Layer* layer) const;

  /** Writes the layer transform tracks with the document-space certificate extent applied. */
  void writeLayerTransformTracks(SVGBuilder& out, const Layer* layer);

  /** Emits the prepared draws of one static layer for one placement through the unified emitter. */
  PreparedWriteResult writePreparedSnapshot(SVGBuilder& out, const Layer* layer, float alpha,
                                            const SVGFrameSnapshot* snapshot,
                                            const LeafOpacityTracks* opacity,
                                            const LeafTransformTracks* transform,
                                            const LeafPaintTracks* paint, LayerPlacement placement);

  struct AccumulatedGeometry {
    const Element* element = nullptr;
    Matrix transform = {};
    // Alpha in effect where the geometry was collected. Painters multiply this in, so a Group's
    // alpha reaches geometry even when the painter lives outside the Group.
    float alpha = 1.0f;
    const TextBox* textBox = nullptr;
    std::vector<SVGGroupTransformStep> animatedGroups = {};
    // Pre-built Repeater copy this geometry belongs to, when its copies channel animates. The
    // painter applies the factor once; the copy's own group alpha is not folded into `alpha`.
    const Repeater* copyRepeater = nullptr;
    size_t copyIndex = 0;
    float copyFactor = 1.0f;
    // Paint overrides accumulated from TextModifiers for this Text. Empty means the text has no
    // override and can use the regular native/font/path emission.
    std::vector<GlyphPaintStyle> glyphStyles = {};
    // Final glyph matrices produced by TextPath. Empty means the text follows its own layout.
    std::vector<GlyphTransformOverride> glyphTransforms = {};
  };

  // One deferred output emitted after the whole element list has been applied. TextModifiers only
  // mutate already captured geometry, so a painter that appeared before a modifier still paints the
  // modifier's final result; emitting each painter at the end in author order reproduces the source
  // "apply every element, then draw every captured painter" rule.
  struct PendingOutput {
    enum class Kind { Paint, TextBoxGroup };
    Kind kind = Kind::Paint;
    FillStrokeInfo fs = {};
    size_t begin = 0;
    size_t end = 0;
    const Repeater* copyRepeater = nullptr;
    size_t copyIndex = 0;
    float copyFactor = 1.0f;
    const TextBox* textBox = nullptr;
    std::vector<Element*> elements = {};
    Matrix transform = {};
    float alpha = 1.0f;
    bool wrapTransform = false;
    const Group* animatedBox = nullptr;
    Matrix parentTransform = {};
  };

  // Emits every deferred painter / native text box in the order it was captured.
  void flushPendingOutputs(SVGBuilder& out, const std::vector<AccumulatedGeometry>& accumulator);

  // Deferred painters / native text boxes of the element list currently being applied.
  std::vector<PendingOutput> _pendingOutputs = {};

  // Layer / element writing
  void writeLayerContents(SVGBuilder& out, const Layer* layer, const Matrix& transform = {},
                          float alpha = 1.0f,
                          LayerPlacement targetPlacement = LayerPlacement::Background,
                          bool acceptAnyPlacement = false);
  void writeElements(SVGBuilder& out, const std::vector<Element*>& elements,
                     const Matrix& transform, float alpha, const TextBox* parentTextBox = nullptr,
                     LayerPlacement targetPlacement = LayerPlacement::Background,
                     bool acceptAnyPlacement = false,
                     const std::vector<SVGGroupTransformStep>& groupPath = EmptyGroupPath());
  void processVectorScope(SVGBuilder& out, const std::vector<Element*>& elements,
                          const Matrix& transform, float alpha, const TextBox* parentTextBox,
                          std::vector<AccumulatedGeometry>& accumulator, size_t scopeStart,
                          LayerPlacement targetPlacement, bool acceptAnyPlacement,
                          const std::vector<SVGGroupTransformStep>& groupPath = EmptyGroupPath());
  void emitGeometryWithFs(SVGBuilder& out, const AccumulatedGeometry& entry,
                          const FillStrokeInfo& fs, float alpha);

  // Closes a shape element, emitting the painter SMIL children first when the Fill / Stroke carry
  // an animation. The self-closing form is kept otherwise so static output stays byte-identical.
  void finishShapeElement(SVGBuilder& out, const FillStrokeInfo& fs, float alpha);
  void finishTextElement(SVGBuilder& out, const FillStrokeInfo& fs, float alpha,
                         const std::string& content);

  // Shape writing
  void writeRectangle(SVGBuilder& out, const Rectangle* rect, const FillStrokeInfo& fs,
                      const Matrix& m, float alpha);
  void writeRectangleElement(SVGBuilder& out, float x, float y, float w, float h, float roundness,
                             const Matrix& m, const FillStrokeInfo& fs, float alpha);
  void writeEllipse(SVGBuilder& out, const Ellipse* ellipse, const FillStrokeInfo& fs,
                    const Matrix& m, float alpha);
  void writeEllipseElement(SVGBuilder& out, float cx, float cy, float rx, float ry, float x,
                           float y, float w, float h, const Matrix& m, const FillStrokeInfo& fs,
                           float alpha);
  void writePreparedStrokePath(SVGBuilder& out, const tgfx::Path& path, const Matrix& m,
                               const Stroke* stroke, float alpha);
  /**
   * Writes a clipPath (inside) or mask (outside) holding `geometryData` for a doubled stroke and
   * returns the generated id. `bounds` is only used by the mask background rect.
   */
  std::string writeStrokeAlignmentDefs(const std::string& geometryData, const Rect& bounds,
                                       const Stroke* stroke, bool inside);
  /**
   * Opens a <circle> or <ellipse> with the given geometry attributes. The caller owns the content
   * and closing, so the element can host clip/mask attributes and SMIL children.
   */
  void writeEllipseStart(SVGBuilder& out, float cx, float cy, float rx, float ry, const Matrix& m);
  /**
   * Writes an animated ellipse clipPath (inside) or mask (outside) whose child repeats the same
   * geometry attribute tracks as the painted ellipse.
   */
  std::string writeEllipseAlignmentDefs(const Ellipse* ellipse, float cx, float cy, float rx,
                                        float ry, bool inside, const Rect& bounds,
                                        const Stroke* stroke);
  void writePath(SVGBuilder& out, const Path* path, const FillStrokeInfo& fs, const Matrix& m,
                 float alpha);
  void writeText(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m,
                 float alpha);
  void writeTextAsPath(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m,
                       float alpha);
  void writeTextWithGlyphStyles(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                const Matrix& m, float alpha,
                                const std::vector<GlyphPaintStyle>& styles,
                                const std::vector<GlyphTransformOverride>& transforms);
  void writeTextWithGlyphStylesAt(SVGBuilder& out, const Text* text, float originX, float originY,
                                  const FillStrokeInfo& fs, const Matrix& m, float alpha,
                                  const std::vector<GlyphPaintStyle>& styles,
                                  const std::vector<GlyphTransformOverride>& transforms);
  void writeStyledGlyphRun(SVGBuilder& out, const std::vector<GlyphDrawItem>& items, size_t start,
                           size_t end, const GlyphPaintStyle& style, const FillStrokeInfo& fs,
                           float alpha);

  // Emits a glyph run at an explicit origin: one <g> carrying the run's painters, then per-glyph
  // <path> / <image> children. Shared by the standalone Text path and by a TextBox run that carries
  // pre-shaped GlyphRun data.
  bool WriteGlyphGeometry(SVGBuilder& out, const Text* text, float originX, float originY,
                          const FillStrokeInfo& fs, float alpha, const std::string& transform);
  // WOFF2 path: renders pre-shaped GlyphRun glyphs as a real <text> element referencing the
  // generated @font-face font, using PUA Unicode characters mapped 1:1 to glyph IDs. Returns
  // false when the run cannot be losslessly expressed as <text> (per-glyph scales / skews,
  // bitmap font, or every glyph is GID 0); the caller falls back to writeTextAsPath in that case.
  bool writeTextAsFont(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m,
                       float alpha, const Woff2FontResult& fontResult);
  void writeTextWithLayout(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs,
                           const TextLayoutResult& layoutResult, const Matrix& m, float alpha);
  void writeTextBoxGroup(SVGBuilder& out, const TextBox* textBox,
                         const std::vector<Element*>& elements, const Matrix& transform,
                         float alpha);

  // Gradient / pattern defs (write to _defs)
  void writeGradientStops(const std::vector<ColorStop*>& stops, bool animateStops);
  void finishGradientDef(const Node* gradient, const Matrix& matrix,
                         const std::vector<ColorStop*>& stops, bool fitsToGeometry,
                         bool animateStops, bool allowGeometryAnimation = true);
  void writeColorSourceDef(const ColorSource* source, const std::string& id);
  std::string writeImagePatternDef(const ImagePattern* pattern, const Rect& shapeBounds);
  std::string getColorSourceRef(const ColorSource* source, float* outAlpha,
                                const Rect& shapeBounds = {});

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
                                      const SVGShadowOverrides* overrides = nullptr);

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
  // Emits a <clipPath> in _defs for layer->scrollRect and returns the generated id.
  // Caller wires the id onto the group as clip-path="url(#...)".
  std::string writeScrollRectClipDef(const Layer* layer);
  // Writes the non-content attributes of a layer's <g> (id, data-*, transform,
  // opacity, style, filter, mask/clipPath, scrollRect clip). Geometry and child
  // layers are emitted separately after closeElementStart() in writeLayer.
  // Used for the no-mask path that emits a single <g>; with a mask the writer
  // splits attributes across an outer/inner pair via the helpers below.
  void writeLayerGroupAttributes(SVGBuilder& out, const Layer* layer);
  // Outer-<g> attributes (no transform). These are interpreted in the layer's
  // *parent* coordinate space — crucial for mask/clip-path so the mask
  // userSpaceOnUse coordinates land in the same space tgfx evaluates the
  // mask in (Layer::getMaskData uses mask->getRelativeMatrix3D(owner), which
  // resolves to the parent space when mask and owner share a parent).
  void writeLayerOuterAttributes(SVGBuilder& out, const Layer* layer);
  // Inner-<g> attributes (transform + scrollRect clip). Applied below the
  // outer <g> so the layer's own transform never reinterprets the mask.
  void writeLayerInnerAttributes(SVGBuilder& out, const Layer* layer);
  // Emits contents + composition layers + child layers. Used both for the
  // needs-group path (inside the <g>) and for the bare-through path.
  // suppressOwnBackground skips this layer's background draws because a closed
  // composite patch replaced them; its foreground and remaining children stay vector.
  void writeLayerBody(SVGBuilder& out, const Layer* layer, const std::string& layerPath,
                      float perChildAlpha = 1.0f, bool suppressOwnBackground = false);

  // Writes flood-color (and optional flood-opacity) on the current feFlood element, with Display
  // P3 override when the color's colorSpace is DisplayP3.
  void applyFloodColor(const Color& color, const Node* owner, const char* channelName);

  // Fill / stroke attribute helpers
  void applyFillAttributes(SVGBuilder& out, const Fill* fill, const Rect& shapeBounds = {},
                           std::string* p3Style = nullptr, float alphaMultiplier = 1.0f);
  void applyStrokeAttributes(SVGBuilder& out, const Stroke* stroke, const Rect& shapeBounds = {},
                             std::string* p3Style = nullptr, float alphaMultiplier = 1.0f);
  // Shared paint-color emission for both fill and stroke. Writes the paint attribute
  // (e.g. "fill") plus its "-opacity" sibling and accumulates the Display P3 / blend-mode
  // CSS fragments into p3Style. Centralizes the alpha math and the default-#000000 rule.
  void applyPaintColor(SVGBuilder& out, const char* paintAttr, const ColorSource* color,
                       float painterAlpha, BlendMode blendMode, const Rect& shapeBounds,
                       float alphaMultiplier, std::string* p3Style);
  // Writes fill, stroke, and the optional collected P3 style fragment as SVG attributes.
  // Every geometry writer ends with this three-call sequence so keeping it together
  // avoids forgetting a step and makes the painter apply order explicit.
  void applyPainters(SVGBuilder& out, const FillStrokeInfo& fs, const Rect& shapeBounds,
                     float alpha);
  static void applyP3Style(SVGBuilder& out, const std::string& p3Style);
};

//==============================================================================
// SVGWriter – gradient / pattern defs
//==============================================================================

void SVGWriter::writeGradientStops(const std::vector<ColorStop*>& stops, bool animateStops) {
  for (const auto* stop : stops) {
    _defs->openElement("stop");
    _defs->addAttribute("offset", FloatToString(stop->offset));
    float alpha = stop->color.alpha;
    std::string srgbHex = ColorToSVGString(stop->color);
    _defs->addAttribute("stop-color", srgbHex);
    if (alpha < 1.0f) {
      _defs->addAttribute("stop-opacity", FloatToString(alpha));
    }
    bool colorAnimated = animateStops && _animWriter.HasStopColorAnimates(stop);
    bool mixedColorSpaces = animateStops && _animWriter.StopColorTrackMixesColorSpaces(stop);
    if (colorAnimated && mixedColorSpaces) {
      // One SMIL track carries one color space, so a mixed stop cannot be expressed without
      // changing the authored interpolation domain.
      addWarning("ColorStop '" + stop->id +
                     "' mixes sRGB and Display P3 keyframes; the stop colour track is rejected.",
                 "color-space", SVGDiagnosticAction::Rejected, stop);
    } else if (stop->color.colorSpace == ColorSpace::DisplayP3) {
      std::string style;
      style.reserve(120);
      style += "stop-color:";
      style += srgbHex;
      style += ";stop-color:";
      style += ColorToDisplayP3String(stop->color);
      style += ";stop-opacity:";
      style += FloatToString(alpha);
      style += ';';
      _defs->addAttribute("style", style);
    }
    if (animateStops && _animWriter.HasStopAnimates(stop)) {
      _defs->closeElementStart();
      _animWriter.WriteStopAnimates(*_defs, stop);
      _defs->closeElement();
    } else {
      _defs->closeElementSelfClosing();
    }
  }
}

void SVGWriter::finishGradientDef(const Node* gradient, const Matrix& matrix,
                                  const std::vector<ColorStop*>& stops, bool fitsToGeometry,
                                  bool animateStops, bool allowGeometryAnimation) {
  // When fitsToGeometry is true the gradient coordinates live in normalized
  // (0-1) space mapped to each geometry's bounding box — SVG's
  // objectBoundingBox mode provides exactly this semantic. When false the
  // coordinates are in the parent container's document space, so userSpaceOnUse
  // is correct.
  Matrix effectiveMatrix = matrix;
  bool useUserSpace = !fitsToGeometry;
  if (fitsToGeometry && !_gradientUserSpaceBounds.isEmpty()) {
    // The painter is shared across multiple child geometries (e.g. the
    // per-glyph <path>s of a text run), so objectBoundingBox would re-fit the
    // gradient to each glyph's own box. Bake the run's bounding box into the
    // gradient transform and emit userSpaceOnUse so the normalized (0-1)
    // coordinates fit the whole run once. The unit-box → run-box matrix is
    // pre-multiplied so it applies after the gradient's own matrix, matching
    // objectBoundingBox's coordinate order.
    const Rect& b = _gradientUserSpaceBounds;
    constexpr float MinFitScale = 1.0f / 16.0f;
    float sx = std::max(b.width, MinFitScale);
    float sy = std::max(b.height, MinFitScale);
    Matrix bboxMatrix = {sx, 0.0f, 0.0f, sy, b.x, b.y};
    effectiveMatrix = bboxMatrix * matrix;
    useUserSpace = true;
  }
  _defs->addAttribute("gradientUnits", useUserSpace ? "userSpaceOnUse" : "objectBoundingBox");
  if (!effectiveMatrix.isIdentity()) {
    _defs->addAttribute("gradientTransform", MatrixToSVGTransform(effectiveMatrix));
  }
  bool animateGeometry = allowGeometryAnimation && gradient != nullptr &&
                         _animWriter.HasGradientGeometryAnimates(gradient);
  if (stops.empty() && !animateGeometry) {
    _defs->closeElementSelfClosing();
  } else {
    _defs->closeElementStart();
    if (animateGeometry) {
      _animWriter.WriteGradientGeometryAnimates(*_defs, gradient);
    }
    if (!stops.empty()) {
      writeGradientStops(stops, animateStops);
    }
    _defs->closeElement();
  }
}

void SVGWriter::writeColorSourceDef(const ColorSource* source, const std::string& id) {
  switch (source->nodeType()) {
    case NodeType::LinearGradient: {
      auto grad = static_cast<const LinearGradient*>(source);
      float dx = grad->endPoint.x - grad->startPoint.x;
      float dy = grad->endPoint.y - grad->startPoint.y;
      bool degenerate = dx * dx + dy * dy < 1e-8f;
      bool animateGeometry = _animWriter.HasGradientGeometryAnimates(grad);
      if (degenerate && animateGeometry) {
        if (_animationStrict) {
          addWarning("linear gradient '" + grad->id +
                         "' is degenerate before the animation starts; Strict rejects it.",
                     "animation-rejected", SVGDiagnosticAction::Rejected);
          _rejected = true;
          return;
        }
        addWarning("linear gradient '" + grad->id +
                       "' is degenerate before the animation starts; the geometry track is "
                       "dropped.",
                   "animation-rejected", SVGDiagnosticAction::Dropped);
      }
      _defs->openElement("linearGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("x1", grad->startPoint.x);
      _defs->addRequiredAttribute("y1", grad->startPoint.y);
      _defs->addRequiredAttribute("x2", grad->endPoint.x);
      _defs->addRequiredAttribute("y2", grad->endPoint.y);
      std::vector<ColorStop*> stops = grad->colorStops;
      if (stops.size() > 1 && degenerate) {
        // tgfx collapses a zero-length linear gradient to its first color; SVG would paint the
        // last stop instead.
        stops = {stops.front()};
      }
      finishGradientDef(grad, grad->matrix, stops, grad->fitsToGeometry, true,
                        !(degenerate && animateGeometry));
      break;
    }
    case NodeType::RadialGradient: {
      auto grad = static_cast<const RadialGradient*>(source);
      bool degenerate = grad->radius < 1e-4f && grad->radius >= 0.0f;
      bool animateGeometry = _animWriter.HasGradientGeometryAnimates(grad);
      if (degenerate && animateGeometry) {
        if (_animationStrict) {
          addWarning("radial gradient '" + grad->id +
                         "' is degenerate before the animation starts; Strict rejects it.",
                     "animation-rejected", SVGDiagnosticAction::Rejected);
          _rejected = true;
          return;
        }
        addWarning("radial gradient '" + grad->id +
                       "' is degenerate before the animation starts; the geometry track is "
                       "dropped.",
                   "animation-rejected", SVGDiagnosticAction::Dropped);
      }
      _defs->openElement("radialGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("cx", grad->center.x);
      _defs->addRequiredAttribute("cy", grad->center.y);
      _defs->addRequiredAttribute("r", grad->radius);
      std::vector<ColorStop*> stops = grad->colorStops;
      if (stops.size() > 1 && degenerate) {
        // A near-zero radial gradient collapses to its last color in tgfx.
        stops = {stops.back()};
      }
      finishGradientDef(grad, grad->matrix, stops, grad->fitsToGeometry, true,
                        !(degenerate && animateGeometry));
      break;
    }
    case NodeType::ConicGradient: {
      // SVG has no conic/sweep gradient primitive (CSS `conic-gradient` is a
      // paint only available in HTML). Degrade to a radial gradient centred
      // at the conic's center so the stops still appear; the angular
      // distribution is lost — matches PPT's path="circle" fallback. When
      // fitsToGeometry is true the center is already in normalized space and
      // objectBoundingBox handles it; when false use a fixed pixel radius.
      auto grad = static_cast<const ConicGradient*>(source);
      for (const auto* stop : grad->colorStops) {
        if (_animWriter.HasStopAnimates(stop)) {
          if (_animationStrict) {
            addWarning("ColorStop '" + stop->id +
                           "' on a conic gradient is not a native stop host; Strict rejects it.",
                       "animation-rejected", SVGDiagnosticAction::Rejected);
            _rejected = true;
            return;
          }
          addWarning("ColorStop '" + stop->id +
                         "' on a conic gradient is not a native stop host; the stop track is "
                         "dropped.",
                     "animation-rejected", SVGDiagnosticAction::Dropped);
          break;
        }
      }
      _defs->addRawContent(std::string(_indentSpaces, ' ') +
                           "<!-- conic gradient degraded to radial -->\n");
      _defs->openElement("radialGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("cx", grad->center.x);
      _defs->addRequiredAttribute("cy", grad->center.y);
      _defs->addAttribute("r", grad->fitsToGeometry ? 0.5f : 100.0f);
      finishGradientDef(grad, grad->matrix, grad->colorStops, grad->fitsToGeometry, false);
      break;
    }
    case NodeType::DiamondGradient: {
      // SVG has no diamond gradient either; radial is the closest portable
      // approximation. Same authoring caveat as ConicGradient.
      auto grad = static_cast<const DiamondGradient*>(source);
      for (const auto* stop : grad->colorStops) {
        if (_animWriter.HasStopAnimates(stop)) {
          if (_animationStrict) {
            addWarning("ColorStop '" + stop->id +
                           "' on a diamond gradient is not a native stop host; Strict rejects it.",
                       "animation-rejected", SVGDiagnosticAction::Rejected);
            _rejected = true;
            return;
          }
          addWarning("ColorStop '" + stop->id +
                         "' on a diamond gradient is not a native stop host; the stop track is "
                         "dropped.",
                     "animation-rejected", SVGDiagnosticAction::Dropped);
          break;
        }
      }
      _defs->addRawContent(std::string(_indentSpaces, ' ') +
                           "<!-- diamond gradient degraded to radial -->\n");
      _defs->openElement("radialGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("cx", grad->center.x);
      _defs->addRequiredAttribute("cy", grad->center.y);
      _defs->addRequiredAttribute("r", grad->radius);
      finishGradientDef(grad, grad->matrix, grad->colorStops, grad->fitsToGeometry, false);
      break;
    }
    default:
      break;
  }
}

// Computes the axis-aligned document-space rect occupied by an ImagePattern's image after
// the pattern matrix and scaleMode fit are applied. Returns false when the matrix carries
// rotation, skew, or negative scale — those cases have no faithful <image>/preserveAspectRatio
// representation and the caller must fall back to the matrix-driven path. Mirrors PPT's
// ComputePlacedImageRect so SVG and PPTX agree on the placement contract.
static bool ComputePlacedImageRectSVG(const ImagePattern* pattern, int imgW, int imgH,
                                      const Rect& shapeBounds, Rect* result) {
  const auto& M = pattern->matrix;
  if (std::fabs(M.b) > 1e-6f || std::fabs(M.c) > 1e-6f) {
    return false;
  }
  if (M.a <= 0 || M.d <= 0) {
    return false;
  }
  float transformedW = static_cast<float>(imgW) * M.a;
  float transformedH = static_cast<float>(imgH) * M.d;
  if (transformedW <= 0 || transformedH <= 0) {
    return false;
  }
  if (pattern->scaleMode == ScaleMode::None) {
    *result = Rect::MakeXYWH(M.tx, M.ty, transformedW, transformedH);
    return true;
  }
  if (shapeBounds.isEmpty()) {
    return false;
  }
  float sx = shapeBounds.width / transformedW;
  float sy = shapeBounds.height / transformedH;
  switch (pattern->scaleMode) {
    case ScaleMode::Stretch:
      *result = Rect::MakeXYWH(shapeBounds.x, shapeBounds.y, shapeBounds.width, shapeBounds.height);
      return true;
    case ScaleMode::LetterBox: {
      float s = std::min(sx, sy);
      float w = transformedW * s;
      float h = transformedH * s;
      *result = Rect::MakeXYWH(shapeBounds.x + (shapeBounds.width - w) / 2.0f,
                               shapeBounds.y + (shapeBounds.height - h) / 2.0f, w, h);
      return true;
    }
    case ScaleMode::Zoom: {
      float s = std::max(sx, sy);
      float w = transformedW * s;
      float h = transformedH * s;
      *result = Rect::MakeXYWH(shapeBounds.x + (shapeBounds.width - w) / 2.0f,
                               shapeBounds.y + (shapeBounds.height - h) / 2.0f, w, h);
      return true;
    }
    case ScaleMode::None:
      break;
  }
  return false;
}

std::string SVGWriter::writeImagePatternDef(const ImagePattern* pattern, const Rect& shapeBounds) {
  bool imageAnimated = _animWriter.HasImagePatternAnimates(pattern);
  if (!pattern->image) {
    if (imageAnimated) {
      addWarning("ImagePattern image animation has no base Image resource for its pattern bounds.",
                 "image-resource-missing", SVGDiagnosticAction::Rejected, pattern);
      _rejected = true;
    }
    return {};
  }
  const char* imageRendering = pattern->filterMode == FilterMode::Nearest ? "pixelated" : nullptr;
  bool mimeRecognized = true;
  int resolvedWidth = 0;
  int resolvedHeight = 0;
  std::string failureReason = {};
  std::string href = {};
  const bool runtimeImage = pattern->image->getRuntimeImage() != nullptr;
  auto* context = runtimeImage ? _gpu.lockContext() : nullptr;
  href = GetImageHref(pattern->image, _context->session.get(), currentScopePath(),
                      _context->budget.get(), &mimeRecognized, ImageConsumer::ImagePattern, context,
                      &resolvedWidth, &resolvedHeight, &failureReason);
  if (runtimeImage) {
    _gpu.unlock();
  }
  if (href.empty()) {
    if (imageAnimated || runtimeImage) {
      addWarning(
          "ImagePattern cannot resolve its base image bytes: " +
              (failureReason.empty() ? std::string("image bytes are unavailable") : failureReason),
          "image-resource-missing", SVGDiagnosticAction::Rejected, pattern);
      _rejected = true;
      return {};
    }
    if (_context->budget != nullptr && _context->budget->failed()) {
      addWarning("ImagePattern dropped: the encoded byte budget was exhausted.", "budget-exceeded",
                 SVGDiagnosticAction::Rejected);
      return {};
    }
    addWarning(
        "ImagePattern dropped: image bytes unavailable (no inline data and on-disk read "
        "from filePath '" +
        pattern->image->filePath + "' failed); the affected fill will be empty.");
    return {};
  }
  if (!mimeRecognized) {
    addWarning(
        "ImagePattern: encoded bytes are outside the PNG/JPEG/WebP/GIF set; declared with the "
        "MIME type sniffed from the payload (application/octet-stream when unrecognised) — "
        "viewers may fail to decode.");
  }

  std::string defId = generateId("pattern");

  // Detect which tile modes we need to handle. Decal is intentionally excluded from
  // needsBaking: a Decal-only pattern paints the image once with the matrix/scaleMode
  // placement and leaves the outside transparent, which is already what the native
  // non-baking branch below emits (and crucially RenderTiledPattern ignores scaleMode,
  // so baking would crop the image to the shape origin and lose LetterBox/Zoom/Stretch
  // fit). Mirror and Clamp have no portable SVG primitive and still require baking.
  // A fitted source already covers the whole shape, so a repeated tile coincides with the first
  // one. Only the unfitted (matrix-driven) case has a real tile grid.
  bool needsNativeTiling =
      pattern->scaleMode == ScaleMode::None &&
      (pattern->tileModeX == TileMode::Repeat || pattern->tileModeY == TileMode::Repeat);
  bool needsBaking =
      (pattern->tileModeX == TileMode::Mirror || pattern->tileModeY == TileMode::Mirror ||
       pattern->tileModeX == TileMode::Clamp || pattern->tileModeY == TileMode::Clamp);
  if (imageAnimated && needsBaking) {
    // A baked tile freezes one frame's pixels, so it cannot carry the ImageRef dictionary.
    addWarning("ImagePattern image animation with Mirror/Clamp tiling requires a per-frame bake.",
               "unsupported-feature", SVGDiagnosticAction::Rejected, pattern);
    _rejected = true;
    return {};
  }

  // Mirror and Clamp have no portable SVG primitive, so they need a new effect bitmap. The static
  // policy decides what that means: VectorOnly forbids adding one, PreserveAppearance must produce
  // it or fail, and only BestEffort may keep an explicitly reported approximation.
  if (needsBaking && !shapeBounds.isEmpty()) {
    if (_rejectUnsupported) {
      addWarning(
          "ImagePattern with Mirror/Clamp tiling was rejected by staticPolicy VectorOnly: it "
          "requires a newly rendered effect bitmap.",
          "unsupported-feature", SVGDiagnosticAction::Rejected);
      _rejected = true;
      return {};
    }
    int w = static_cast<int>(ceilf(shapeBounds.width));
    int h = static_cast<int>(ceilf(shapeBounds.height));
    float pixelScale = _rasterScale;
    auto outputBounds = ToTGFX(shapeBounds);
    ImageResourceLimits limits = {};
    auto budget = _context->budget;
    if (budget != nullptr) {
      limits.maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
      limits.maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
      limits.maxPixelBytes = limits.maxPixels > std::numeric_limits<size_t>::max() / 4
                                 ? std::numeric_limits<size_t>::max()
                                 : limits.maxPixels * 4;
    }
    ResourceResult tiled = {};
    auto context = _gpu.lockContext();
    if (context != nullptr) {
      auto resource = _context->session->resolveImage(pattern->image, ImageConsumer::ImagePattern,
                                                      limits, context, currentScopePath());
      tiled = RenderTiledPattern(context, pattern, *resource, outputBounds, outputBounds,
                                 pixelScale, limits);
      _gpu.unlock();
    }
    if (tiled.state == ResourceState::Ready && tiled.encodedData != nullptr &&
        tiled.encodedData->size() > 0) {
      // Successfully baked the pattern to PNG - embed as data URI
      if (_context->budget != nullptr &&
          !_context->budget->consume(SVGBudgetKind::EncodedBytes, tiled.encodedData->size())) {
        addWarning("ImagePattern bake exceeds the encoded byte budget; the fill is empty.",
                   "budget-exceeded", SVGDiagnosticAction::Rejected);
        _rejected = true;
        return {};
      }
      std::string base64Data = Base64Encode(tiled.encodedData->bytes(), tiled.encodedData->size());
      href = "data:image/png;base64," + base64Data;

      _defs->openElement("pattern");
      _defs->addAttribute("id", defId);
      _defs->addAttribute("patternUnits", "userSpaceOnUse");
      _defs->addAttributeIfNonZero("x", shapeBounds.x);
      _defs->addAttributeIfNonZero("y", shapeBounds.y);
      _defs->addAttribute("width", static_cast<float>(w));
      _defs->addAttribute("height", static_cast<float>(h));
      _defs->closeElementStart();
      _defs->openElement("image");
      _defs->addAttribute("href", href);
      _defs->addAttribute("x", 0.0f);
      _defs->addAttribute("y", 0.0f);
      _defs->addAttribute("width", static_cast<float>(w));
      _defs->addAttribute("height", static_cast<float>(h));
      _defs->addAttribute("preserveAspectRatio", "none");
      _defs->closeElementSelfClosing();
      _defs->closeElement();
      return "url(#" + defId + ")";
    }
    if (_bakeUnsupported) {
      // PreserveAppearance cannot turn a failed bake into a silently different appearance.
      addWarning(
          "ImagePattern Mirror/Clamp bake failed under staticPolicy PreserveAppearance; the "
          "fill cannot be preserved (" +
              tiled.reason + ").",
          "unsupported-feature", SVGDiagnosticAction::Rejected);
      _rejected = true;
      return {};
    }
    // BestEffort reports the semantic loss instead of silently picking another wrap mode.
    addWarning(needsNativeTiling
                   ? "ImagePattern: Mirror/Clamp tile bake failed; the Mirror/Clamp axis "
                     "falls back to Repeat tiling and loses its wrap mode."
                   : "ImagePattern: Mirror/Clamp tile bake failed; falling back to a single "
                     "image fill, the Mirror/Clamp wrap mode will be lost.",
               "unsupported-feature", SVGDiagnosticAction::Approximated);
  }

  // Fall back to native SVG pattern handling for Repeat mode and non-bakeable cases.
  // All paths use patternUnits="userSpaceOnUse" so that <image> width/height are in
  // pixel coordinates — objectBoundingBox would reinterpret them as bbox fractions,
  // making the raster content invisible or distorted.
  int imgW = resolvedWidth;
  int imgH = resolvedHeight;
  bool hasImageSize = imgW > 0 && imgH > 0;

  _defs->openElement("pattern");
  _defs->addAttribute("id", defId);
  _defs->addAttribute("patternUnits", "userSpaceOnUse");

  if (hasImageSize && !shapeBounds.isEmpty() && needsNativeTiling) {
    // Tile size equals the source image pixel dimensions; the pattern matrix is
    // applied via patternTransform so the tile grid scales/rotates/translates
    // correctly without distorting the raster content.
    _defs->addRequiredAttribute("width", static_cast<float>(imgW));
    _defs->addRequiredAttribute("height", static_cast<float>(imgH));
    if (!pattern->matrix.isIdentity()) {
      _defs->addAttribute("patternTransform", MatrixToSVGTransform(pattern->matrix));
    }
    _defs->closeElementStart();
    _defs->openElement("image");
    _defs->addAttribute("href", href);
    if (imageRendering != nullptr) {
      _defs->addAttribute("image-rendering", imageRendering);
    }
    _defs->addRequiredAttribute("width", static_cast<float>(imgW));
    _defs->addRequiredAttribute("height", static_cast<float>(imgH));
  } else if (hasImageSize && !shapeBounds.isEmpty()) {
    // Non-tiling fallback: single tile covers the entire shape bounds so the
    // image appears exactly once. Compute the placed image rect (matrix +
    // scaleMode) so LetterBox / Zoom / Stretch produce the correct fit instead
    // of stretching the raw image across each shape (ScaleMode::None preserves
    // the prior matrix-driven behaviour).
    _defs->addAttributeIfNonZero("x", shapeBounds.x);
    _defs->addAttributeIfNonZero("y", shapeBounds.y);
    _defs->addRequiredAttribute("width", shapeBounds.width);
    _defs->addRequiredAttribute("height", shapeBounds.height);
    _defs->closeElementStart();
    _defs->openElement("image");
    _defs->addAttribute("href", href);
    if (imageRendering != nullptr) {
      _defs->addAttribute("image-rendering", imageRendering);
    }
    Rect placed = {};
    if (ComputePlacedImageRectSVG(pattern, imgW, imgH, shapeBounds, &placed)) {
      _defs->addAttributeIfNonZero("x", placed.x - shapeBounds.x);
      _defs->addAttributeIfNonZero("y", placed.y - shapeBounds.y);
      _defs->addRequiredAttribute("width", placed.width);
      _defs->addRequiredAttribute("height", placed.height);
      // The placed rect already factors in matrix scale and scaleMode fit, so
      // tell SVG to stretch the image bitmap exactly to that rect.
      _defs->addAttribute("preserveAspectRatio", "none");
    } else {
      // Rotation, skew, or negative scale: fall back to raw matrix-driven
      // positioning at natural pixel size (matches ScaleMode::None behaviour
      // without the scaleMode fit, since no axis-aligned rect can express it).
      _defs->addRequiredAttribute("width", static_cast<float>(imgW));
      _defs->addRequiredAttribute("height", static_cast<float>(imgH));
      if (!pattern->matrix.isIdentity()) {
        Matrix localMatrix = pattern->matrix;
        localMatrix.tx -= shapeBounds.x;
        localMatrix.ty -= shapeBounds.y;
        _defs->addAttribute("transform", MatrixToSVGTransform(localMatrix));
      }
    }
  } else {
    _defs->addAttribute("width", "100%");
    _defs->addAttribute("height", "100%");
    _defs->closeElementStart();
    _defs->openElement("image");
    _defs->addAttribute("href", href);
    if (imageRendering != nullptr) {
      _defs->addAttribute("image-rendering", imageRendering);
    }
    if (hasImageSize) {
      _defs->addRequiredAttribute("width", static_cast<float>(imgW));
      _defs->addRequiredAttribute("height", static_cast<float>(imgH));
    }
    if (!pattern->matrix.isIdentity()) {
      _defs->addAttribute("transform", MatrixToSVGTransform(pattern->matrix));
    }
  }

  if (imageAnimated) {
    _defs->closeElementStart();
    if (!_animWriter.WriteImagePatternAnimates(*_defs, pattern)) {
      _rejected = true;
    }
    _defs->closeElement();
  } else {
    _defs->closeElementSelfClosing();
  }
  _defs->closeElement();
  return "url(#" + defId + ")";
}

std::string SVGWriter::getColorSourceRef(const ColorSource* source, float* outAlpha,
                                         const Rect& shapeBounds) {
  if (!source) {
    return "none";
  }
  if (source->nodeType() == NodeType::SolidColor) {
    auto solid = static_cast<const SolidColor*>(source);
    if (outAlpha) {
      *outAlpha = solid->color.alpha;
    }
    return ColorToSVGString(solid->color);
  }
  if (source->nodeType() == NodeType::LinearGradient ||
      source->nodeType() == NodeType::RadialGradient ||
      source->nodeType() == NodeType::ConicGradient ||
      source->nodeType() == NodeType::DiamondGradient) {
    std::string defId = generateId("grad");
    writeColorSourceDef(source, defId);
    if (outAlpha) {
      *outAlpha = 1.0f;
    }
    return "url(#" + defId + ")";
  }
  if (source->nodeType() == NodeType::ImagePattern) {
    auto ref = writeImagePatternDef(static_cast<const ImagePattern*>(source), shapeBounds);
    if (!ref.empty()) {
      if (outAlpha) {
        *outAlpha = 1.0f;
      }
      return ref;
    }
  }
  return "none";
}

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

  auto d = std::clamp(density, 0.0f, 1.0f);
  int lower = 0;
  int upper = 0;
  // Maps density to a percentile band [lower, upper] in the luminance histogram:
  //   dark  (isDark=true ): d=0→[25,25], d=1→[ 0,49]
  //   bright (isDark=false): d=0→[74,74], d=1→[50,99]
  // The band narrows at d=0 and widens toward the extremes as density increases,
  // producing a continuous noise density gradient.
  if (isDark) {
    lower = std::clamp(static_cast<int>(std::lround(-25.0f * d + 25.0f)), 0, 99);
    upper = std::clamp(static_cast<int>(std::lround(24.0f * d + 25.0f)), 0, 99);
  } else {
    lower = std::clamp(static_cast<int>(std::lround(-24.0f * d + 74.0f)), 0, 99);
    upper = std::clamp(static_cast<int>(std::lround(25.0f * d + 74.0f)), 0, 99);
  }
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

  auto d = std::clamp(density, 0.0f, 1.0f);
  int lower = std::clamp(static_cast<int>(std::lround(-25.0f * d + 25.0f)), 0, 99);
  int upper = std::clamp(static_cast<int>(std::lround(24.0f * d + 25.0f)), 0, 99);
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

void SVGWriter::writeFilterList(const std::vector<LayerFilter*>& filters, int& shadowIndex,
                                std::string& currentSource) {
  int colorMatrixIndex = 0;
  int blurIndex = 0;
  int noiseIndex = 0;
  int alphaIndex = 0;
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
        // Filters chain: the shadow reads the alpha of the previous stage's complete output, so a
        // second shadow accumulates the first one's offset instead of restarting from the source.
        std::string alphaInput = alphaChainInput(currentSource, &alphaIndex);
        std::string shadowResult =
            writeDropShadowFragment(shadow->blurX, shadow->blurY, shadow->offsetX, shadow->offsetY,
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
                                               const SVGShadowOverrides* overrides) {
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
  // The SVG filter region is specified as a percentage of the source bbox,
  // so we use a fixed baseline of 50% and bump it up when any effect needs
  // more. Using percentages (rather than absolute pixels) keeps the region
  // correct regardless of the element's actual size.
  float marginLeft = 0;
  float marginRight = 0;
  float marginTop = 0;
  float marginBottom = 0;
  constexpr float BLUR_MULTIPLIER = 3.0f;
  // Chained shadows consume the previous stage's offset output, so their displacement and blur
  // accumulate across the chain instead of being measured one filter at a time.
  float accumulatedOffsetX = 0;
  float accumulatedOffsetY = 0;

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

  std::string filterId = generateId("filter");
  _defs->openElement("filter");
  _defs->addAttribute("id", filterId);
  _defs->addAttribute("x", "-" + FloatToString(pctLeft) + "%");
  _defs->addAttribute("y", "-" + FloatToString(pctTop) + "%");
  _defs->addAttribute("width", FloatToString(100.0f + pctLeft + pctRight) + "%");
  _defs->addAttribute("height", FloatToString(100.0f + pctTop + pctBottom) + "%");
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
  if (hasValidMask(layer)) {
    // The filter sits on the outer <g> that has no transform, so its user-space region must be
    // expressed in that parent space.
    auto matrix = ToTGFX(BuildLayerMatrix(layer));
    if (!matrix.isFinite()) {
      return rejectNativeEffectDefs(layer, "the layer transform is not finite.");
    }
    bounds = matrix.mapRect(bounds);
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
    defId = _context->uniqueId(desired);
  }
  // Mask layers are referenced through Layer::mask and are not part of doc.layers, so the document
  // layout pass never measures them. Measure the mask subtree here; otherwise its geometry resolves
  // to a zero preferred size and the mask body is emitted empty.
  auto* layoutMask = static_cast<LayoutNode*>(const_cast<Layer*>(maskLayer));
  layoutMask->updateSize(_layoutContext);
  // A mask body can itself be masked. The inner def must exist before the outer <mask> start tag
  // is written, because a def cannot be nested inside another def's body.
  std::string nestedMaskId = {};
  if (!isClipPath && hasValidMask(maskLayer)) {
    nestedMaskId = writeMaskDef(maskLayer->mask, maskLayer, maskLayer->maskType);
  }
  SVGBuilder paintDefs(true, _indentSpaces, 0, 4096, _context->xmlBudget);
  _defs->openElement(tag);
  _defs->addAttribute("id", defId);
  if (maskType == MaskType::Alpha) {
    _defs->addAttribute("style", "mask-type:alpha");
  }
  _defs->closeElementStart();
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
  nestedWriter.BeginLayerInstance(currentScopePath());
  (nestedWriter.*writer)(*_defs, maskLayer);
  nestedWriter.EndLayerInstance();
  _rejected = _rejected || nestedWriter.rejected();
  _defs->closeElement();
  std::string paintDefsStr = paintDefs.release();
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
  // The authored element walk is a second interpreter, so only BestEffort may keep it.
  const bool allowAuthoredFallback = !_rejectUnsupported && !_bakeUnsupported;
  const bool preparedBody = snapshot != nullptr && layer->composition == nullptr &&
                            (layer->contents.empty() || !snapshot->draws.empty());
  if (!preparedBody && !allowAuthoredFallback) {
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' mask content has no prepared draws under the selected static policy.",
               "mask-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
    _rejected = true;
    return;
  }
  std::string transform = MatrixToSVGTransform(_maskContentTransform);
  std::string filterId;
  if (!layer->filters.empty() || !layer->styles.empty()) {
    filterId = writeFilterAndStyleDefs(layer->filters, layer->styles, layer);
  }
  const char* blendStr =
      layer->blendMode != BlendMode::Normal ? BlendModeToSVGString(layer->blendMode) : nullptr;
  bool needsWrapper = !transform.empty() || layer->alpha < 1.0f || !filterId.empty() ||
                      blendStr != nullptr || !_nestedMaskRef.empty();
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
    // Prepared draws stay in layer space; the wrapper above supplies the mask placement matrix.
    SVGLayerPathScope activePath(&_currentLayerPath, snapshot->layerPath);
    _animWriter.SetLayerContext(snapshot);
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
    if (background == PreparedWriteResult::Failed || foreground == PreparedWriteResult::Failed) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' mask content failed its prepared draw contract.",
                 "mask-prepared-failed", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      bodyWritten = true;
    } else if (background == PreparedWriteResult::Unavailable ||
               foreground == PreparedWriteResult::Unavailable) {
      if (!allowAuthoredFallback) {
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
    // Masks consume the alpha union of every painter, so the fallback walks both placements once.
    addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' mask content falls back to authored vector emission.",
               "mask-prepared-fallback", SVGDiagnosticAction::Dropped, layer);
    if (layer->composition != nullptr) {
      for (const auto* compLayer : layer->composition->layers) {
        writeLayer(out, compLayer);
      }
    } else {
      writeLayerContents(out, layer, {}, 1.0f, LayerPlacement::Background,
                         /*acceptAnyPlacement=*/true);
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
  const bool allowAuthoredFallback = !_rejectUnsupported && !_bakeUnsupported;
  const SVGInstanceLayerSnapshot* snapshot = _maskBodySnapshot;
  if (snapshot == nullptr || snapshot->source != layer ||
      snapshot->instancePath != currentScopePath()) {
    snapshot = scopedSnapshot(layer);
  }
  if (snapshot == nullptr) {
    if (!allowAuthoredFallback) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' clip content has no prepared draws under the selected policy.",
                 "clip-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return;
    }
    writeLayerContents(out, layer, transform, 1.0f, LayerPlacement::Background,
                       /*acceptAnyPlacement=*/true);
    return;
  }
  std::string transformString = MatrixToSVGTransform(transform);
  bool wrapped = !transformString.empty();
  if (wrapped) {
    out.openElement("g");
    out.addAttribute("transform", transformString);
    out.closeElementStart();
  }
  SVGLayerPathScope activePath(&_currentLayerPath, snapshot->layerPath);
  _animWriter.SetLayerContext(snapshot);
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
    if (!allowAuthoredFallback) {
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' clip content cannot be served by its prepared snapshot.",
                 "clip-prepared-unavailable", SVGDiagnosticAction::Rejected, layer);
      _rejected = true;
      return;
    }
    writeLayerContents(out, layer, transform, 1.0f, LayerPlacement::Background,
                       /*acceptAnyPlacement=*/true);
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

void SVGWriter::applyPaintColor(SVGBuilder& out, const char* paintAttr, const ColorSource* color,
                                float painterAlpha, BlendMode blendMode, const Rect& shapeBounds,
                                float alphaMultiplier, std::string* p3Style) {
  float alpha = 1.0f;
  // Per PAGX spec, Fill/Stroke defaults to opaque black (#000000) when no color is specified.
  std::string paintStr = color ? getColorSourceRef(color, &alpha, shapeBounds) : "#000000";
  out.addAttribute(paintAttr, paintStr);
  float effectiveAlpha = alpha * painterAlpha * alphaMultiplier;
  if (_pendingRepeaterCopy != nullptr) {
    if (paintAttr != nullptr && std::strcmp(paintAttr, "fill") == 0) {
      _pendingFillBaseAlpha = effectiveAlpha;
    } else if (paintAttr != nullptr && std::strcmp(paintAttr, "stroke") == 0) {
      _pendingStrokeBaseAlpha = effectiveAlpha;
    }
    effectiveAlpha *= _pendingRepeaterCopy->factor;
  }
  std::string opacityAttr = paintAttr;
  opacityAttr += "-opacity";
  if (effectiveAlpha < 1.0f) {
    out.addAttribute(opacityAttr.c_str(), FloatToString(effectiveAlpha));
  }
  if (p3Style) {
    AppendP3ColorStyle(*p3Style, paintAttr, color, paintStr, effectiveAlpha);
    AppendBlendModeStyle(*p3Style, blendMode);
  }
}

void SVGWriter::applyFillAttributes(SVGBuilder& out, const Fill* fill, const Rect& shapeBounds,
                                    std::string* p3Style, float alphaMultiplier) {
  if (!fill) {
    out.addAttribute("fill", "none");
    return;
  }
  applyPaintColor(out, "fill", fill->color, fill->alpha, fill->blendMode, shapeBounds,
                  alphaMultiplier, p3Style);
  if (fill->fillRule == FillRule::EvenOdd) {
    // <clipPath> children are tested with clip-rule; fill-rule has no effect there.
    out.addAttribute(_clipPathContent ? "clip-rule" : "fill-rule", "evenodd");
  }
}

void SVGWriter::applyStrokeAttributes(SVGBuilder& out, const Stroke* stroke,
                                      const Rect& shapeBounds, std::string* p3Style,
                                      float alphaMultiplier) {
  if (!stroke) {
    return;
  }
  // tgfx StrokeStyle::apply skips non-positive widths entirely, so an authored 0 must not be
  // emitted as a hairline.
  if (stroke->width <= 0.0f) {
    out.addAttribute("stroke", "none");
    return;
  }
  applyPaintColor(out, "stroke", stroke->color, stroke->alpha, stroke->blendMode, shapeBounds,
                  alphaMultiplier, p3Style);
  ApplyStrokeShapeAttributes(out, stroke);
}

void SVGWriter::applyP3Style(SVGBuilder& out, const std::string& p3Style) {
  if (!p3Style.empty()) {
    out.addAttribute("style", p3Style);
  }
}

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

void SVGWriter::applyPainters(SVGBuilder& out, const FillStrokeInfo& fs, const Rect& shapeBounds,
                              float alpha) {
  _pendingFillBaseAlpha = 1.0f;
  _pendingStrokeBaseAlpha = 1.0f;
  std::string p3Style;
  applyFillAttributes(out, fs.fill, shapeBounds, &p3Style, alpha);
  applyStrokeAttributes(out, fs.stroke, shapeBounds, &p3Style, alpha);
  applyP3Style(out, p3Style);
}

//==============================================================================
// SVGWriter – shape elements
//==============================================================================

void SVGWriter::finishShapeElement(SVGBuilder& out, const FillStrokeInfo& fs, float alpha) {
  // The pending chain is only populated for Groups that actually own an animation channel, so it is
  // a reliable "this element will host SMIL children" test before the start tag closes.
  const Element* geometry = _pendingGeometry;
  bool hasGroupAnimation = _pendingGroupSteps != nullptr;
  bool hasGeometryAnimation = geometry != nullptr && _animWriter.HasShapeGeometryAnimates(geometry);
  bool hasPathDataAnimation = geometry != nullptr && _pendingPathAnimatedData == geometry;
  bool hasPolystarDataAnimation = geometry != nullptr && _pendingPolystarAnimated != nullptr &&
                                  _resolver.sourceOf(geometry) == _pendingPolystarAnimated;
  bool hasBakedDataAnimation = geometry != nullptr && _pendingBakedTrack.baked == geometry &&
                               _pendingBakedTrack.source != nullptr &&
                               !_pendingBakedTrack.values.empty();
  bool hasGroupOpacity =
      hasGroupAnimation && !_animWriter.HasPainterOpacityAnimates(fs.fill, fs.stroke) &&
      _animWriter.HasElementOpacityAnimates(_pendingGroupSteps->data(), _pendingGroupSteps->size());
  bool hasCopyOpacity =
      _pendingRepeaterCopy != nullptr && (fs.fill != nullptr || fs.stroke != nullptr);
  if (hasCopyOpacity) {
    // Two opacity writes on one attribute would fight; keep the copy track only when the painter
    // has no opacity animation of its own.
    if (_animWriter.HasPainterAnimates(fs.fill, fs.stroke) || hasGroupOpacity) {
      addWarning("animated painters inside an animated Repeater copy are not supported.",
                 "repeater-copies", SVGDiagnosticAction::Rejected);
      _rejected = true;
      hasCopyOpacity = false;
    }
  }
  if (!hasGroupAnimation && !hasGeometryAnimation && !hasPathDataAnimation &&
      !hasPolystarDataAnimation && !hasBakedDataAnimation && !hasCopyOpacity &&
      !_animWriter.HasPainterAnimates(fs.fill, fs.stroke)) {
    out.closeElementSelfClosing();
    return;
  }
  out.closeElementStart();
  if (hasGroupAnimation) {
    _animWriter.WriteElementTransformAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), _pendingStaticTransform);
  }
  if (hasGeometryAnimation) {
    _animWriter.WriteShapeGeometryAnimates(out, geometry, fs.stroke);
  }
  if (hasPathDataAnimation) {
    _animWriter.WritePathDataAnimates(out, geometry, _pendingPathRenderPosition,
                                      _pendingPathRenderScale);
  }
  if (hasPolystarDataAnimation) {
    _animWriter.WritePolystarDataAnimates(out, _pendingPolystarAnimated);
  }
  if (hasBakedDataAnimation) {
    _animWriter.WriteSampledDataAnimates(out, _pendingBakedTrack);
  }
  if (hasGroupOpacity) {
    if (fs.fill != nullptr) {
      _animWriter.WriteElementOpacityAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), alpha, "fill-opacity");
    }
    if (fs.stroke != nullptr) {
      _animWriter.WriteElementOpacityAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), alpha, "stroke-opacity");
    }
  }
  if (hasCopyOpacity) {
    _animWriter.WriteRepeaterCopyOpacityAnimates(
        out, _pendingRepeaterCopy->repeater, _pendingRepeaterCopy->copyIndex, _pendingFillBaseAlpha,
        _pendingStrokeBaseAlpha, fs.fill != nullptr, fs.stroke != nullptr);
  }
  _animWriter.WritePainterAnimates(out, fs.fill, fs.stroke, alpha);
  out.closeElement();
}

void SVGWriter::finishTextElement(SVGBuilder& out, const FillStrokeInfo& fs, float alpha,
                                  const std::string& content) {
  bool hasGroupAnimation = _pendingGroupSteps != nullptr;
  bool hasGroupOpacity =
      hasGroupAnimation && !_animWriter.HasPainterOpacityAnimates(fs.fill, fs.stroke) &&
      _animWriter.HasElementOpacityAnimates(_pendingGroupSteps->data(), _pendingGroupSteps->size());
  bool hasCopyOpacity =
      _pendingRepeaterCopy != nullptr && (fs.fill != nullptr || fs.stroke != nullptr);
  if (hasCopyOpacity && (_animWriter.HasPainterAnimates(fs.fill, fs.stroke) || hasGroupOpacity)) {
    addWarning("animated painters inside an animated Repeater copy are not supported.",
               "repeater-copies", SVGDiagnosticAction::Rejected);
    _rejected = true;
    hasCopyOpacity = false;
  }
  if (!hasGroupAnimation && !hasCopyOpacity &&
      !_animWriter.HasPainterAnimates(fs.fill, fs.stroke)) {
    out.closeElementWithText(content);
    return;
  }
  // The SMIL children go in before the character data so the emitted text node stays free of the
  // indentation newlines a nested layout would introduce.
  out.closeElementStart();
  if (hasGroupAnimation) {
    _animWriter.WriteElementTransformAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), _pendingStaticTransform);
  }
  if (hasGroupOpacity) {
    if (fs.fill != nullptr) {
      _animWriter.WriteElementOpacityAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), alpha, "fill-opacity");
    }
    if (fs.stroke != nullptr) {
      _animWriter.WriteElementOpacityAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), alpha, "stroke-opacity");
    }
  }
  if (hasCopyOpacity) {
    _animWriter.WriteRepeaterCopyOpacityAnimates(
        out, _pendingRepeaterCopy->repeater, _pendingRepeaterCopy->copyIndex, _pendingFillBaseAlpha,
        _pendingStrokeBaseAlpha, fs.fill != nullptr, fs.stroke != nullptr);
  }
  _animWriter.WritePainterAnimates(out, fs.fill, fs.stroke, alpha);
  out.addTextContent(content);
  out.closeElement();
}

// Filters an adaptive dash pattern into the path so the emitted geometry already carries the
// stretched pattern. Returns false when the pattern is empty or the effect filters nothing.
static bool BuildAdaptiveDashPath(tgfx::Path* path, const Stroke* stroke) {
  if (path == nullptr || stroke == nullptr) {
    return false;
  }
  auto pattern = BuildStrokeDashPattern(stroke);
  if (pattern.empty()) {
    return false;
  }
  auto effect = tgfx::PathEffect::MakeDash(pattern.data(), static_cast<int>(pattern.size()),
                                           stroke->dashOffset, true);
  return effect != nullptr && effect->filterPath(path);
}

void SVGWriter::writeRectangleElement(SVGBuilder& out, float x, float y, float w, float h,
                                      float roundness, const Matrix& m, const FillStrokeInfo& fs,
                                      float alpha) {
  std::string transform = MatrixToSVGTransform(m);
  out.openElement("rect");
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.addAttributeIfNonZero("x", x);
  out.addAttributeIfNonZero("y", y);
  out.addRequiredAttribute("width", w);
  out.addRequiredAttribute("height", h);
  if (roundness > 0) {
    out.addAttribute("rx", roundness);
    out.addAttribute("ry", roundness);
  }
  Rect bounds = Rect::MakeXYWH(x, y, w, h);
  applyPainters(out, fs, bounds, alpha);
  finishShapeElement(out, fs, alpha);
}

void SVGWriter::writeRectangle(SVGBuilder& out, const Rectangle* rect, const FillStrokeInfo& fs,
                               const Matrix& m, float alpha) {
  auto renderPos = rect->renderPosition();
  auto renderSize = rect->renderSize();
  float x = renderPos.x - renderSize.width / 2.0f;
  float y = renderPos.y - renderSize.height / 2.0f;
  float w = renderSize.width;
  float h = renderSize.height;
  float roundness = rect->roundness;
  // tgfx clamps zero / negative axes to a 5e-3 micro contour so stroke, cap and dash effects
  // still have a well-defined path. A fill on that contour has no visible area and is skipped.
  constexpr float MICRO_EXTENT = 5e-3f;
  bool degenerate = w < MICRO_EXTENT || h < MICRO_EXTENT;
  if (degenerate) {
    if (fs.stroke == nullptr || fs.stroke->width <= 0.0f) {
      return;
    }
    w = std::max(w, MICRO_EXTENT);
    h = std::max(h, MICRO_EXTENT);
    x = renderPos.x - w / 2.0f;
    y = renderPos.y - h / 2.0f;
    roundness = std::min(roundness, std::min(w, h) / 2.0f);
  }

  // A non-centred stroke must move its own geometry, not the shared fill geometry.
  bool adaptiveDash = !degenerate && fs.stroke != nullptr && fs.stroke->dashAdaptive &&
                      !fs.stroke->dashes.empty() && fs.stroke->align == StrokeAlign::Center &&
                      (_animWriter.plan() == nullptr || _animWriter.plan()->empty());
  if (adaptiveDash) {
    tgfx::Path dashedPath = {};
    Rect rectBounds = Rect::MakeXYWH(x, y, w, h);
    if (roundness > 0) {
      dashedPath.addRoundRect(ToTGFX(rectBounds), roundness, roundness);
    } else {
      dashedPath.addRect(ToTGFX(rectBounds));
    }
    if (BuildAdaptiveDashPath(&dashedPath, fs.stroke)) {
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha);
      }
      writePreparedStrokePath(out, dashedPath, m, fs.stroke, alpha);
      return;
    }
  }
  bool splitFillAndStroke = !degenerate && fs.fill != nullptr && fs.stroke != nullptr &&
                            fs.stroke->align != StrokeAlign::Center;
  if (splitFillAndStroke) {
    FillStrokeInfo fillOnly = {};
    fillOnly.fill = fs.fill;
    writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha);
    float strokeX = x;
    float strokeY = y;
    float strokeWidth = w;
    float strokeHeight = h;
    float strokeRoundness = roundness;
    ApplyStrokeBoxInset(fs.stroke, strokeX, strokeY, strokeWidth, strokeHeight, &strokeRoundness);
    FillStrokeInfo strokeOnly = {};
    strokeOnly.stroke = fs.stroke;
    writeRectangleElement(out, strokeX, strokeY, strokeWidth, strokeHeight, strokeRoundness, m,
                          strokeOnly, alpha);
    return;
  }

  if (!degenerate) {
    ApplyStrokeBoxInset(fs.stroke, x, y, w, h, &roundness);
  }
  writeRectangleElement(out, x, y, w, h, roundness, m, fs, alpha);
}

void SVGWriter::writePreparedStrokePath(SVGBuilder& out, const tgfx::Path& path, const Matrix& m,
                                        const Stroke* stroke, float alpha) {
  float scaleX = std::sqrt(m.a * m.a + m.b * m.b);
  float scaleY = std::sqrt(m.c * m.c + m.d * m.d);
  float scale = std::max({scaleX, scaleY, 1e-6f});
  std::string pathData;
  if (!TGFXPathToSVGString(path, &pathData, 200000, 0.25f / scale) || pathData.empty()) {
    return;
  }
  Stroke dashed = *stroke;
  dashed.dashes.clear();
  dashed.dashOffset = 0.0f;
  FillStrokeInfo fs = {};
  fs.stroke = &dashed;
  out.openElement("path");
  out.addAttribute("d", pathData);
  auto transform = MatrixToSVGTransform(m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  applyPainters(out, fs, FromTGFX(path.getBounds()), alpha);
  finishShapeElement(out, fs, alpha);
}

std::string SVGWriter::writeStrokeAlignmentDefs(const std::string& geometryData, const Rect& bounds,
                                                const Stroke* stroke, bool inside) {
  if (stroke == nullptr) {
    return {};
  }
  if (inside) {
    auto id = generateId("strokeClip");
    _defs->openElement("clipPath");
    _defs->addAttribute("id", id);
    _defs->closeElementStart();
    _defs->openElement("path");
    _defs->addAttribute("d", geometryData);
    _defs->closeElementSelfClosing();
    _defs->closeElement();
    return id;
  }
  float pad = std::max(stroke->width, 1.0f) * 2.0f;
  auto id = generateId("strokeMask");
  _defs->openElement("mask");
  _defs->addAttribute("id", id);
  _defs->addAttribute("maskUnits", "userSpaceOnUse");
  _defs->addRequiredAttribute("x", bounds.x - pad);
  _defs->addRequiredAttribute("y", bounds.y - pad);
  _defs->addRequiredAttribute("width", bounds.width + pad * 2.0f);
  _defs->addRequiredAttribute("height", bounds.height + pad * 2.0f);
  _defs->closeElementStart();
  _defs->openElement("rect");
  _defs->addRequiredAttribute("x", bounds.x - pad);
  _defs->addRequiredAttribute("y", bounds.y - pad);
  _defs->addRequiredAttribute("width", bounds.width + pad * 2.0f);
  _defs->addRequiredAttribute("height", bounds.height + pad * 2.0f);
  _defs->addAttribute("fill", "#FFFFFF");
  _defs->closeElementSelfClosing();
  _defs->openElement("path");
  _defs->addAttribute("d", geometryData);
  _defs->addAttribute("fill", "#000000");
  _defs->closeElementSelfClosing();
  _defs->closeElement();
  return id;
}

void SVGWriter::writeEllipseStart(SVGBuilder& out, float cx, float cy, float rx, float ry,
                                  const Matrix& m) {
  std::string transform = MatrixToSVGTransform(m);
  if (FloatNearlyZero(rx - ry)) {
    out.openElement("circle");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addRequiredAttribute("cx", cx);
    out.addRequiredAttribute("cy", cy);
    out.addRequiredAttribute("r", rx);
  } else {
    out.openElement("ellipse");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addRequiredAttribute("cx", cx);
    out.addRequiredAttribute("cy", cy);
    out.addRequiredAttribute("rx", rx);
    out.addRequiredAttribute("ry", ry);
  }
}

void SVGWriter::writeEllipseElement(SVGBuilder& out, float cx, float cy, float rx, float ry,
                                    float x, float y, float w, float h, const Matrix& m,
                                    const FillStrokeInfo& fs, float alpha) {
  writeEllipseStart(out, cx, cy, rx, ry, m);
  Rect bounds = Rect::MakeXYWH(x, y, w, h);
  applyPainters(out, fs, bounds, alpha);
  finishShapeElement(out, fs, alpha);
}

std::string SVGWriter::writeEllipseAlignmentDefs(const Ellipse* ellipse, float cx, float cy,
                                                 float rx, float ry, bool inside,
                                                 const Rect& bounds, const Stroke* stroke) {
  if (ellipse == nullptr || stroke == nullptr) {
    return {};
  }
  if (inside) {
    auto id = generateId("strokeClip");
    _defs->openElement("clipPath");
    _defs->addAttribute("id", id);
    _defs->closeElementStart();
    writeEllipseStart(*_defs, cx, cy, rx, ry, {});
    _defs->closeElementStart();
    _animWriter.WriteShapeGeometryAnimates(*_defs, ellipse, nullptr);
    _defs->closeElement();
    return id;
  }
  float pad = std::max(stroke->width, 1.0f) * 2.0f;
  auto id = generateId("strokeMask");
  _defs->openElement("mask");
  _defs->addAttribute("id", id);
  _defs->addAttribute("maskUnits", "userSpaceOnUse");
  _defs->addRequiredAttribute("x", bounds.x - pad);
  _defs->addRequiredAttribute("y", bounds.y - pad);
  _defs->addRequiredAttribute("width", bounds.width + pad * 2.0f);
  _defs->addRequiredAttribute("height", bounds.height + pad * 2.0f);
  _defs->closeElementStart();
  _defs->openElement("rect");
  _defs->addRequiredAttribute("x", bounds.x - pad);
  _defs->addRequiredAttribute("y", bounds.y - pad);
  _defs->addRequiredAttribute("width", bounds.width + pad * 2.0f);
  _defs->addRequiredAttribute("height", bounds.height + pad * 2.0f);
  _defs->addAttribute("fill", "#FFFFFF");
  _defs->closeElementSelfClosing();
  writeEllipseStart(*_defs, cx, cy, rx, ry, {});
  _defs->closeElementStart();
  _animWriter.WriteShapeGeometryAnimates(*_defs, ellipse, nullptr);
  _defs->closeElement();
  _defs->closeElement();
  return id;
}

void SVGWriter::writeEllipse(SVGBuilder& out, const Ellipse* ellipse, const FillStrokeInfo& fs,
                             const Matrix& m, float alpha) {
  auto renderSize = ellipse->renderSize();
  auto renderPos = ellipse->renderPosition();
  float w = renderSize.width;
  float h = renderSize.height;
  constexpr float MICRO_EXTENT = 5e-3f;
  bool degenerate = w < MICRO_EXTENT || h < MICRO_EXTENT;
  if (degenerate) {
    if (fs.stroke == nullptr || fs.stroke->width <= 0.0f) {
      return;
    }
    w = std::max(w, MICRO_EXTENT);
    h = std::max(h, MICRO_EXTENT);
  }
  float rx = w / 2.0f;
  float ry = h / 2.0f;
  float x = renderPos.x - rx;
  float y = renderPos.y - ry;

  bool adaptiveDash = !degenerate && fs.stroke != nullptr && fs.stroke->dashAdaptive &&
                      !fs.stroke->dashes.empty() && fs.stroke->align == StrokeAlign::Center &&
                      (_animWriter.plan() == nullptr || _animWriter.plan()->empty());
  if (adaptiveDash) {
    tgfx::Path dashedPath = {};
    dashedPath.addOval(ToTGFX(Rect::MakeXYWH(x, y, w, h)));
    if (BuildAdaptiveDashPath(&dashedPath, fs.stroke)) {
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fillOnly, alpha);
      }
      writePreparedStrokePath(out, dashedPath, m, fs.stroke, alpha);
      return;
    }
  }
  if (!degenerate && fs.stroke != nullptr && fs.stroke->align != StrokeAlign::Center) {
    if (_animWriter.HasShapeGeometryAnimates(ellipse)) {
      // The geometry attributes must stay on an <ellipse>/<circle> host, so the clip/mask repeats
      // the same attribute tracks instead of freezing a converted path.
      Rect extent = _animWriter.EllipseAnimationBounds(ellipse);
      if (extent.isEmpty()) {
        extent = Rect::MakeXYWH(x, y, w, h);
      }
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fillOnly, alpha);
      }
      bool inside = fs.stroke->align == StrokeAlign::Inside;
      std::string clipId = inside ? writeEllipseAlignmentDefs(ellipse, x + rx, y + ry, rx, ry, true,
                                                              extent, fs.stroke)
                                  : std::string();
      std::string maskId = inside ? std::string()
                                  : writeEllipseAlignmentDefs(ellipse, x + rx, y + ry, rx, ry,
                                                              false, extent, fs.stroke);
      Stroke doubled = *fs.stroke;
      doubled.width *= 2.0f;
      FillStrokeInfo strokeOnly = {};
      strokeOnly.stroke = &doubled;
      writeEllipseStart(out, x + rx, y + ry, rx, ry, m);
      if (!clipId.empty()) {
        out.addAttribute("clip-path", "url(#" + clipId + ")");
      }
      if (!maskId.empty()) {
        out.addAttribute("mask", "url(#" + maskId + ")");
      }
      applyPainters(out, strokeOnly, extent, alpha);
      finishShapeElement(out, strokeOnly, alpha);
      return;
    }
    // Shrinking the radii is only exact for circles, so an ellipse swaps to a path and uses the
    // same doubled-stroke clip/mask as any other path.
    tgfx::Path oval = {};
    oval.addOval(ToTGFX(Rect::MakeXYWH(x, y, w, h)));
    float scaleX = std::sqrt(m.a * m.a + m.b * m.b);
    float scaleY = std::sqrt(m.c * m.c + m.d * m.d);
    float scale = std::max({scaleX, scaleY, 1e-6f});
    std::string ovalData;
    if (TGFXPathToSVGString(oval, &ovalData, 200000, 0.25f / scale) && !ovalData.empty()) {
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fillOnly, alpha);
      }
      bool inside = fs.stroke->align == StrokeAlign::Inside;
      Rect ovalBounds = Rect::MakeXYWH(x, y, w, h);
      std::string clipId =
          inside ? writeStrokeAlignmentDefs(ovalData, {}, fs.stroke, true) : std::string();
      std::string maskId =
          inside ? std::string() : writeStrokeAlignmentDefs(ovalData, ovalBounds, fs.stroke, false);
      Stroke doubled = *fs.stroke;
      doubled.width *= 2.0f;
      FillStrokeInfo strokeOnly = {};
      strokeOnly.stroke = &doubled;
      out.openElement("path");
      auto transform = MatrixToSVGTransform(m);
      if (!transform.empty()) {
        out.addAttribute("transform", transform);
      }
      if (!clipId.empty()) {
        out.addAttribute("clip-path", "url(#" + clipId + ")");
      }
      if (!maskId.empty()) {
        out.addAttribute("mask", "url(#" + maskId + ")");
      }
      out.addAttribute("d", ovalData);
      applyPainters(out, strokeOnly, ovalBounds, alpha);
      finishShapeElement(out, strokeOnly, alpha);
      return;
    }
    addWarning("Ellipse '" + ellipse->id +
                   "' stroke alignment cannot be converted to a path; using an inset ellipse.",
               "stroke-align-approximated", SVGDiagnosticAction::Approximated);
  }
  writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fs, alpha);
}

static std::vector<float> BuildStrokeDashPattern(const Stroke* stroke) {
  std::vector<float> pattern = stroke->dashes;
  if (pattern.empty()) {
    return pattern;
  }
  if (pattern.size() % 2 != 0) {
    pattern.insert(pattern.end(), stroke->dashes.begin(), stroke->dashes.end());
  }
  if (stroke->cap != LineCap::Square) {
    return pattern;
  }
  float addedPaintLength = 0.0f;
  std::vector<float> simplified = {};
  for (size_t i = 0; i + 1 < pattern.size(); i += 2) {
    float painted = pattern[i];
    float unpainted = pattern[i + 1];
    if (unpainted <= stroke->width) {
      addedPaintLength += painted + unpainted;
    } else {
      simplified.push_back(painted + addedPaintLength);
      simplified.push_back(unpainted);
      addedPaintLength = 0.0f;
    }
  }
  return simplified;
}

void SVGWriter::writePath(SVGBuilder& out, const Path* path, const FillStrokeInfo& fs,
                          const Matrix& m, float alpha) {
  if (!path->data || path->data->isEmpty()) {
    return;
  }
  // Apply layout-resolved placement (matches LayerBuilder::convertPath):
  // shapePath->setPosition(renderPosition()) + path data is scaled by renderScale().
  // Without applying both, raw path data emits at its authored origin and authored
  // size, losing any flex / centerX / layoutBounds-driven centring and sizing.
  //
  // The placement is baked into the path data rather than emitted as a `transform`
  // attribute so the path's user coordinate system equals the parent VectorLayer /
  // VectorGroup space. SVG resolves `userSpaceOnUse` gradients (and ImagePattern
  // `patternUnits="userSpaceOnUse"`) in the *referencing element's* user coordinate
  // system; if a `transform` were emitted, the gradient endPoints — authored in
  // parent space per PAGX semantics (tgfx Gradient with fitsToGeometry=false) — would
  // be reinterpreted as path-local pre-scale coordinates and the gradient would only
  // cover the unscaled fraction of the geometry. Baking keeps SVG and the PAGX
  // renderer's coordinate-space contract identical for fills, strokes, and patterns.
  // PAGX's renderer also keeps `setStrokeWidth(node->width)` on the original (non-scaled)
  // value while geometry is scaled — baking matches that behaviour without further work
  // because stroke-width on this <path> is already evaluated in the same coordinate
  // space as the now-baked path data.
  auto renderPos = path->renderPosition();
  float scale = path->renderScale();
  bool needsBaking = (renderPos.x != 0.0f || renderPos.y != 0.0f || scale != 1.0f);

  PathData baked = PathDataFromSVGString("");
  if (needsBaking) {
    baked = *path->data;
    Matrix bakeMatrix = Matrix::Translate(renderPos.x, renderPos.y) * Matrix::Scale(scale, scale);
    baked.transform(bakeMatrix);
  }
  PathData& emitted = needsBaking ? baked : *path->data;
  std::string originalPathData = PathDataToSVGString(emitted);
  std::string pathData = originalPathData;

  FillStrokeInfo localFs = fs;
  std::optional<Stroke> adjustedStroke = std::nullopt;
  bool clipInside = fs.stroke != nullptr && fs.stroke->align == StrokeAlign::Inside;
  bool maskOutside = fs.stroke != nullptr && fs.stroke->align == StrokeAlign::Outside;
  bool adaptiveDash = fs.stroke != nullptr && fs.stroke->dashAdaptive && !fs.stroke->dashes.empty();
  // The d track carries authored point coordinates. Clip/mask stroke alignment and adaptive dash
  // emit a derived path into defs or into the painted `d`, so an animated point array would not
  // reach those hosts; those combinations are classified as unsupported instead.
  if (_animWriter.HasPathPointAnimates(path) && (clipInside || maskOutside || adaptiveDash)) {
    addWarning("point channels on <Path> '" + path->id +
                   "' are dropped: stroke alignment or adaptive dash rewrites this path before it "
                   "is emitted.",
               "animation-rejected");
    _rejected = _rejected || _rejectUnsupported || _animationStrict;
  }
  std::string clipId;
  std::string maskId;
  if (clipInside || maskOutside || adaptiveDash) {
    adjustedStroke.emplace(*fs.stroke);
    localFs.stroke = &*adjustedStroke;
  }
  if (clipInside) {
    // SVG has no stroke-alignment property. Double the stroke and clip it to the fill region so
    // only the inner half survives.
    adjustedStroke->width *= 2.0f;
    clipId = writeStrokeAlignmentDefs(originalPathData, {}, fs.stroke, true);
  }
  if (maskOutside) {
    // The outside half is the doubled stroke minus the fill region.
    adjustedStroke->width *= 2.0f;
    maskId = writeStrokeAlignmentDefs(originalPathData, emitted.getBounds(), fs.stroke, false);
  }
  if (adaptiveDash) {
    // SVG has no adaptive dash: bake the effect into the centerline and stroke it without a
    // dasharray so the pattern stretches to an integer number of repeats on each segment.
    auto pattern = BuildStrokeDashPattern(fs.stroke);
    auto tgfxPath = ToTGFX(emitted);
    auto effect = tgfx::PathEffect::MakeDash(pattern.data(), static_cast<int>(pattern.size()),
                                             fs.stroke->dashOffset, true);
    std::string dashedData;
    if (!pattern.empty() && effect != nullptr && effect->filterPath(&tgfxPath) &&
        TGFXPathToSVGString(tgfxPath, &dashedData, 200000, 0.25f / std::max(scale, 1e-6f))) {
      pathData = std::move(dashedData);
      adjustedStroke->dashes.clear();
      adjustedStroke->dashOffset = 0.0f;
    }
  }

  _pendingPathAnimatedData = nullptr;
  _pendingPathRenderPosition = renderPos;
  _pendingPathRenderScale = scale;
  if (!clipInside && !maskOutside && !adaptiveDash && _animWriter.HasPathPointAnimates(path)) {
    _pendingPathAnimatedData = path;
  }
  _pendingPolystarAnimated = nullptr;
  _pendingBakedTrack = {};
  if (!clipInside && !maskOutside && !adaptiveDash) {
    const Element* bakedSource = _resolver.sourceOf(path);
    auto scopeIt = _elementScopes.find(path);
    bool hasOutlineModifier = false;
    if (scopeIt != _elementScopes.end() && scopeIt->second != nullptr) {
      for (const auto* element : *scopeIt->second) {
        if (element != nullptr && (element->nodeType() == NodeType::TrimPath ||
                                   element->nodeType() == NodeType::RoundCorner)) {
          hasOutlineModifier = true;
          break;
        }
      }
    }
    // Once a TrimPath / RoundCorner re-bakes the outline, the polystar's own d would bypass that
    // chain; the sampled bake track below carries the full result instead.
    if (bakedSource != nullptr && !hasOutlineModifier &&
        _animWriter.HasPolystarDataAnimates(bakedSource)) {
      _pendingPolystarAnimated = static_cast<const Polystar*>(bakedSource);
    }
  }
  if (!clipInside && !maskOutside && !adaptiveDash && _pendingPolystarAnimated == nullptr) {
    std::vector<const Element*> bakedSources = {};
    if (const auto* single = _resolver.sourceOf(path); single != nullptr) {
      bakedSources.push_back(single);
    } else {
      // A merged path has one baked result but several authored contributors.
      auto merged = _resolver.sourcesOf(path);
      if (merged.size() > 1) {
        bakedSources = std::move(merged);
      }
    }
    auto scope = _elementScopes.find(path);
    bool sourceAnimated = false;
    for (const auto* source : bakedSources) {
      if (_animWriter.HasBakedShapeAnimates(source)) {
        sourceAnimated = true;
        break;
      }
    }
    bool trimAnimated = scope != _elementScopes.end() && scope->second != nullptr &&
                        _animWriter.HasAnimatedModifierScope(*scope->second);
    if (!bakedSources.empty() && (sourceAnimated || trimAnimated) &&
        scope != _elementScopes.end() && scope->second != nullptr) {
      if (!_animWriter.BuildBakedShapeDataTrack(path, &_resolver, *scope->second,
                                                &_pendingBakedTrack)) {
        // Build already reported why; Strict must reject instead of freezing the static bake.
        _rejected = _rejected || _rejectUnsupported || _animationStrict;
      }
    }
  }

  out.openElement("path");
  std::string transform = MatrixToSVGTransform(m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (!clipId.empty()) {
    out.addAttribute("clip-path", "url(#" + clipId + ")");
  }
  if (!maskId.empty()) {
    out.addAttribute("mask", "url(#" + maskId + ")");
  }
  out.addAttribute("d", pathData);
  // After baking, getBounds() returns the painted region directly in parent space —
  // which is the contract `applyPainters` expects for fitsToGeometry gradients and
  // ImagePattern shapeBounds. No additional translate / scale arithmetic needed.
  Rect bounds = needsBaking ? baked.getBounds() : path->data->getBounds();
  applyPainters(out, localFs, bounds, alpha);
  finishShapeElement(out, localFs, alpha);
}

// ── writeTextAsPath ─────────────────────────────────────────────────────────

bool SVGWriter::WriteGlyphGeometry(SVGBuilder& out, const Text* text, float originX, float originY,
                                   const FillStrokeInfo& fs, float alpha,
                                   const std::string& transform) {
  auto items = ComputeGlyphDrawItems(*text, originX, originY);
  if (items.empty()) {
    return false;
  }

  bool strokeAligned = fs.stroke != nullptr && fs.stroke->align != StrokeAlign::Center;
  if (strokeAligned && _animWriter.HasPainterAnimates(fs.fill, fs.stroke)) {
    addWarning(
        "glyph stroke alignment with animated painters is not expressible; using a "
        "centered stroke.",
        "glyph-stroke-align", SVGDiagnosticAction::Approximated);
    strokeAligned = false;
  }
  FillStrokeInfo glyphFs = fs;
  std::optional<Stroke> adjustedStroke = std::nullopt;
  std::string clipId = {};
  std::string maskId = {};
  if (strokeAligned) {
    adjustedStroke.emplace(*fs.stroke);
    adjustedStroke->width *= 2.0f;
    glyphFs.stroke = &*adjustedStroke;
    if (fs.stroke->align == StrokeAlign::Inside) {
      clipId = generateId("glyphStrokeClip");
      _defs->openElement("clipPath");
      _defs->addAttribute("id", clipId);
      _defs->closeElementStart();
      for (const auto& item : items) {
        if (item.pathData == nullptr) {
          continue;
        }
        _defs->openElement("path");
        _defs->addAttribute("d", PathDataToSVGString(*item.pathData));
        _defs->addAttribute("transform", MatrixToSVGTransform(item.transform));
        _defs->closeElementSelfClosing();
      }
      _defs->closeElement();
    } else {
      float minX = std::numeric_limits<float>::max();
      float minY = std::numeric_limits<float>::max();
      float maxX = std::numeric_limits<float>::lowest();
      float maxY = std::numeric_limits<float>::lowest();
      for (const auto& item : items) {
        if (item.pathData == nullptr) {
          continue;
        }
        PathData baked = PathDataFromSVGString("");
        baked = *item.pathData;
        baked.transform(item.transform);
        Rect bounds = baked.getBounds();
        minX = std::min(minX, bounds.x);
        minY = std::min(minY, bounds.y);
        maxX = std::max(maxX, bounds.x + bounds.width);
        maxY = std::max(maxY, bounds.y + bounds.height);
      }
      float pad = std::max(fs.stroke->width, 1.0f) * 2.0f;
      maskId = generateId("glyphStrokeMask");
      _defs->openElement("mask");
      _defs->addAttribute("id", maskId);
      _defs->addAttribute("maskUnits", "userSpaceOnUse");
      _defs->addRequiredAttribute("x", minX - pad);
      _defs->addRequiredAttribute("y", minY - pad);
      _defs->addRequiredAttribute("width", maxX - minX + pad * 2.0f);
      _defs->addRequiredAttribute("height", maxY - minY + pad * 2.0f);
      _defs->closeElementStart();
      _defs->openElement("rect");
      _defs->addRequiredAttribute("x", minX - pad);
      _defs->addRequiredAttribute("y", minY - pad);
      _defs->addRequiredAttribute("width", maxX - minX + pad * 2.0f);
      _defs->addRequiredAttribute("height", maxY - minY + pad * 2.0f);
      _defs->addAttribute("fill", "white");
      _defs->closeElementSelfClosing();
      for (const auto& item : items) {
        if (item.pathData == nullptr) {
          continue;
        }
        _defs->openElement("path");
        _defs->addAttribute("d", PathDataToSVGString(*item.pathData));
        _defs->addAttribute("transform", MatrixToSVGTransform(item.transform));
        _defs->addAttribute("fill", "black");
        _defs->closeElementSelfClosing();
      }
      _defs->closeElement();
    }
  }

  out.openElement("g");
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (!clipId.empty()) {
    out.addAttribute("clip-path", "url(#" + clipId + ")");
  } else if (!maskId.empty()) {
    out.addAttribute("mask", "url(#" + maskId + ")");
  }

  // A gradient must span the whole glyph run, but the fill/stroke here is
  // inherited by every per-glyph <path>, and SVG re-fits both objectBoundingBox
  // and userSpaceOnUse gradients to each <path>'s own coordinate space (each
  // glyph carries its own transform). Bake the glyph transforms into the path
  // data so all glyphs share the group's coordinate space. For fitsToGeometry
  // gradients the run's combined bounds are then baked into gradientTransform
  // (see finishGradientDef); for pixel-space (fitsToGeometry=false) gradients
  // the shared coordinate space alone is enough.
  bool fitGradientToRun = IsGradientSource(fs.fill ? fs.fill->color : nullptr) ||
                          IsGradientSource(fs.stroke ? fs.stroke->color : nullptr);

  if (fitGradientToRun) {
    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();
    for (const auto& item : items) {
      if (item.pathData == nullptr) {
        continue;
      }
      PathData baked = PathDataFromSVGString("");
      baked = *item.pathData;
      baked.transform(item.transform);
      Rect b = baked.getBounds();
      minX = std::min(minX, b.x);
      minY = std::min(minY, b.y);
      maxX = std::max(maxX, b.x + b.width);
      maxY = std::max(maxY, b.y + b.height);
    }
    if (maxX > minX && maxY > minY) {
      _gradientUserSpaceBounds = Rect::MakeLTRB(minX, minY, maxX, maxY);
    }
  }

  // Fill/stroke here only apply to the vector glyph <path> children; <image>
  // children have an intrinsic bitmap and ignore fill. We still emit the group
  // attributes so SVG renderers inherit them onto the glyph paths.
  applyPainters(out, glyphFs, {}, alpha);
  // The gradient def was written by applyPainters; clear the run bounds so the
  // bitmap glyph branch and any nested writers fall back to the default mode.
  _gradientUserSpaceBounds = {};
  out.closeElementStart();
  if (_pendingGroupSteps != nullptr) {
    _animWriter.WriteElementTransformAnimates(out, _pendingGroupSteps->data(),
                                              _pendingGroupSteps->size(), _pendingStaticTransform);
    if (!_animWriter.HasPainterOpacityAnimates(fs.fill, fs.stroke) &&
        _animWriter.HasElementOpacityAnimates(_pendingGroupSteps->data(),
                                              _pendingGroupSteps->size())) {
      if (fs.fill != nullptr) {
        _animWriter.WriteElementOpacityAnimates(out, _pendingGroupSteps->data(),
                                                _pendingGroupSteps->size(), alpha, "fill-opacity");
      }
      if (fs.stroke != nullptr) {
        _animWriter.WriteElementOpacityAnimates(
            out, _pendingGroupSteps->data(), _pendingGroupSteps->size(), alpha, "stroke-opacity");
      }
    }
  }
  _animWriter.WritePainterAnimates(out, fs.fill, fs.stroke, alpha);

  // Vector glyphs become <path> children and bitmap glyphs <image> children, emitted in glyph
  // order because a run may mix both kinds and a later drawable can cover an earlier one.
  for (const auto& item : items) {
    if (item.pathData != nullptr) {
      out.openElement("path");
      if (fitGradientToRun) {
        PathData baked = PathDataFromSVGString("");
        baked = *item.pathData;
        baked.transform(item.transform);
        out.addAttribute("d", PathDataToSVGString(baked));
      } else {
        out.addAttribute("transform", MatrixToSVGTransform(item.transform));
        out.addAttribute("d", PathDataToSVGString(*item.pathData));
      }
      out.closeElementSelfClosing();
      continue;
    }
    // Bitmap glyphs (emoji / colour fonts). Each image is emitted as an <image>
    // element transformed into its per-glyph pixel-space origin. Mirror PPT's
    // writeTextAsPath bitmap loop (PPTExporter.cpp:1566).
    if (item.image == nullptr) {
      continue;
    }
    bool mimeRecognized = true;
    std::string href =
        GetImageHref(item.image, _context->session.get(), currentScopePath(),
                     _context->budget.get(), &mimeRecognized, ImageConsumer::BitmapGlyph);
    if (href.empty()) {
      continue;
    }
    if (!mimeRecognized) {
      addWarning(
          "Glyph bitmap: encoded bytes are outside the PNG/JPEG/WebP/GIF set; declared with the "
          "MIME type sniffed from the payload (application/octet-stream when unrecognised) — "
          "viewers may fail to decode.");
    }
    int imgW = 0;
    int imgH = 0;
    if (!GetImageDimensions(item.image, &imgW, &imgH) || imgW <= 0 || imgH <= 0) {
      continue;
    }
    out.openElement("image");
    out.addAttribute("href", href);
    out.addRequiredAttribute("width", static_cast<float>(imgW));
    out.addRequiredAttribute("height", static_cast<float>(imgH));
    out.addAttribute("transform", MatrixToSVGTransform(item.transform));
    // A bitmap glyph is an <image> child of the run's <g>; fill-opacity does not reach images, so
    // the accumulated layer / group alpha has to be applied here or the glyph stays opaque.
    if (alpha < 1.0f) {
      out.addAttribute("opacity", FloatToString(alpha));
    }
    out.closeElementSelfClosing();
  }

  out.closeElement();
  return true;
}

void SVGWriter::writeTextAsPath(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                const Matrix& m, float alpha) {
  auto renderPos = text->renderPosition();
  // Apply TextBox padding as an additional offset (origin is top-left of box,
  // not centred). Matches writeTextWithLayout's anchor computation.
  if (fs.textBox) {
    // For container-mode text inside a TextBox the caller has already composed
    // the box transform; padding is applied here as an origin shift into the
    // inset rect.
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }
  WriteGlyphGeometry(out, text, renderPos.x, renderPos.y, fs, alpha, MatrixToSVGTransform(m));
}

static bool ComputeGlyphItemsBounds(const std::vector<GlyphDrawItem>& items, size_t start,
                                    size_t end, Rect* bounds) {
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  for (size_t i = start; i < end; i++) {
    if (items[i].pathData == nullptr) {
      continue;
    }
    PathData baked = PathDataFromSVGString("");
    baked = *items[i].pathData;
    baked.transform(items[i].transform);
    auto b = baked.getBounds();
    minX = std::min(minX, b.x);
    minY = std::min(minY, b.y);
    maxX = std::max(maxX, b.x + b.width);
    maxY = std::max(maxY, b.y + b.height);
  }
  if (maxX <= minX || maxY <= minY) {
    return false;
  }
  *bounds = Rect::MakeLTRB(minX, minY, maxX, maxY);
  return true;
}

static void EmitGlyphItemPaths(SVGBuilder& out, const std::vector<GlyphDrawItem>& items,
                               size_t start, size_t end, bool bakeTransforms) {
  for (size_t i = start; i < end; i++) {
    const auto& item = items[i];
    if (item.pathData == nullptr) {
      continue;
    }
    out.openElement("path");
    if (bakeTransforms) {
      PathData baked = PathDataFromSVGString("");
      baked = *item.pathData;
      baked.transform(item.transform);
      out.addAttribute("d", PathDataToSVGString(baked));
    } else {
      out.addAttribute("transform", MatrixToSVGTransform(item.transform));
      out.addAttribute("d", PathDataToSVGString(*item.pathData));
    }
    out.closeElementSelfClosing();
  }
}

static void EmitGlyphItemImages(SVGBuilder& out, const std::vector<GlyphDrawItem>& items,
                                size_t start, size_t end, float alpha, SVGExportBudget* budget,
                                SVGExportSession* session, const std::string& instancePath) {
  for (size_t i = start; i < end; i++) {
    const auto& item = items[i];
    if (item.image == nullptr) {
      continue;
    }
    bool mimeRecognized = true;
    std::string href = GetImageHref(item.image, session, instancePath, budget, &mimeRecognized,
                                    ImageConsumer::BitmapGlyph);
    if (href.empty()) {
      continue;
    }
    int imgW = 0;
    int imgH = 0;
    if (!GetImageDimensions(item.image, &imgW, &imgH) || imgW <= 0 || imgH <= 0) {
      continue;
    }
    out.openElement("image");
    out.addAttribute("href", href);
    out.addRequiredAttribute("width", static_cast<float>(imgW));
    out.addRequiredAttribute("height", static_cast<float>(imgH));
    out.addAttribute("transform", MatrixToSVGTransform(item.transform));
    if (alpha < 1.0f) {
      out.addAttribute("opacity", FloatToString(alpha));
    }
    out.closeElementSelfClosing();
  }
}

void SVGWriter::writeTextWithGlyphStyles(SVGBuilder& out, const Text* text,
                                         const FillStrokeInfo& fs, const Matrix& m, float alpha,
                                         const std::vector<GlyphPaintStyle>& styles,
                                         const std::vector<GlyphTransformOverride>& transforms) {
  auto renderPos = text->renderPosition();
  if (fs.textBox) {
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }
  writeTextWithGlyphStylesAt(out, text, renderPos.x, renderPos.y, fs, m, alpha, styles, transforms);
}

void SVGWriter::writeTextWithGlyphStylesAt(SVGBuilder& out, const Text* text, float originX,
                                           float originY, const FillStrokeInfo& fs, const Matrix& m,
                                           float alpha, const std::vector<GlyphPaintStyle>& styles,
                                           const std::vector<GlyphTransformOverride>& transforms) {
  auto items = ComputeGlyphDrawItems(*text, originX, originY, transforms);
  if (items.empty() || styles.empty()) {
    return;
  }
  std::string transform = MatrixToSVGTransform(m);
  out.openElement("g");
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.closeElementStart();
  size_t start = 0;
  while (start < items.size()) {
    size_t styleIndex = std::min(items[start].glyphIndex, styles.size() - 1);
    const auto& style = styles[styleIndex];
    size_t end = start + 1;
    while (end < items.size()) {
      size_t nextIndex = std::min(items[end].glyphIndex, styles.size() - 1);
      if (!GlyphPaintStylesEqual(style, styles[nextIndex])) {
        break;
      }
      ++end;
    }
    writeStyledGlyphRun(out, items, start, end, style, fs, alpha);
    start = end;
  }
  out.closeElement();
}

void SVGWriter::writeStyledGlyphRun(SVGBuilder& out, const std::vector<GlyphDrawItem>& items,
                                    size_t start, size_t end, const GlyphPaintStyle& style,
                                    const FillStrokeInfo& fs, float alpha) {
  bool hasFill = fs.fill != nullptr;
  bool hasStroke = fs.stroke != nullptr && fs.stroke->width > 0.0f;
  float fillWeight = hasFill ? style.fillColor.alpha : 0.0f;
  float strokeWeight = hasStroke ? style.strokeColor.alpha : 0.0f;
  float runAlpha = alpha * style.alpha;
  Rect runBounds = {};
  bool hasBounds = ComputeGlyphItemsBounds(items, start, end, &runBounds);

  bool hasImage = false;
  for (size_t i = start; i < end; i++) {
    hasImage = hasImage || items[i].image != nullptr;
  }
  if (hasImage) {
    out.openElement("g");
    out.addAttribute("fill", "none");
    out.addAttribute("stroke", "none");
    out.closeElementStart();
    EmitGlyphItemImages(out, items, start, end, runAlpha, _context->budget.get(),
                        _context->session.get(), currentScopePath());
    out.closeElement();
  }

  bool fitGradient = hasBounds && (IsGradientSource(fs.fill ? fs.fill->color : nullptr) ||
                                   IsGradientSource(fs.stroke ? fs.stroke->color : nullptr));

  if (hasFill && fillWeight < 1.0f) {
    std::string p3Style;
    if (fitGradient) {
      _gradientUserSpaceBounds = runBounds;
    }
    out.openElement("g");
    applyFillAttributes(out, fs.fill, runBounds, &p3Style, runAlpha);
    out.addAttribute("stroke", "none");
    applyP3Style(out, p3Style);
    out.closeElementStart();
    EmitGlyphItemPaths(out, items, start, end, fitGradient);
    out.closeElement();
    _gradientUserSpaceBounds = {};
  }
  if (hasFill && fillWeight > 0.0f) {
    std::string p3Style;
    out.openElement("g");
    ApplyOverlayPaintColor(out, "fill", style.fillColor, fillWeight * fs.fill->alpha * runAlpha,
                           &p3Style);
    if (fs.fill->fillRule == FillRule::EvenOdd) {
      out.addAttribute("fill-rule", "evenodd");
    }
    out.addAttribute("stroke", "none");
    applyP3Style(out, p3Style);
    out.closeElementStart();
    EmitGlyphItemPaths(out, items, start, end, false);
    out.closeElement();
  }
  if (hasStroke) {
    Stroke blended = *fs.stroke;
    blended.width = BlendGlyphStrokeWidth(fs.stroke->width, style);
    if (strokeWeight < 1.0f) {
      std::string p3Style;
      if (fitGradient) {
        _gradientUserSpaceBounds = runBounds;
      }
      out.openElement("g");
      out.addAttribute("fill", "none");
      applyStrokeAttributes(out, &blended, runBounds, &p3Style, runAlpha);
      applyP3Style(out, p3Style);
      out.closeElementStart();
      EmitGlyphItemPaths(out, items, start, end, fitGradient);
      out.closeElement();
      _gradientUserSpaceBounds = {};
    }
    if (strokeWeight > 0.0f) {
      std::string p3Style;
      out.openElement("g");
      ApplyOverlayPaintColor(out, "stroke", style.strokeColor,
                             strokeWeight * fs.stroke->alpha * runAlpha, &p3Style);
      ApplyStrokeShapeAttributes(out, &blended);
      out.addAttribute("fill", "none");
      applyP3Style(out, p3Style);
      out.closeElementStart();
      EmitGlyphItemPaths(out, items, start, end, false);
      out.closeElement();
    }
  }
}

// ── writeTextAsFont ─────────────────────────────────────────────────────────
//
// Encodes a Unicode codepoint as UTF-8 and appends to the string. WOFF2 cmap maps
// 0xE000 + (glyphID - 1) → glyphID, so the character we emit is the PUA codepoint that the
// embedded font resolves back to the original glyph index.
static void AppendUTF8Codepoint(std::string& out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

bool SVGWriter::writeTextAsFont(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                const Matrix& m, float alpha, const Woff2FontResult& fontResult) {
  // Plain SVG <text> can express per-character (x, y, rotate) positioning lists, but it cannot
  // express per-glyph scale or skew — those would require a separate <text> element per glyph
  // (defeating the purpose of using <text> for selectability). When the run carries any such
  // transform, signal the caller to fall back to writeTextAsPath.
  for (auto* run : text->glyphRuns) {
    if (!run->scales.empty() || !run->skews.empty()) {
      return false;
    }
    // A per-glyph rotation pivots around mid-advance plus the glyph anchor, while SVG's rotate
    // attribute pivots around each character's own (x, y). Without anchors the two disagree, so
    // rotated runs go through the outline path where the pivot is applied exactly.
    for (size_t i = 0; i < run->rotations.size(); ++i) {
      if (!FloatNearlyZero(run->rotations[i])) {
        return false;
      }
    }
  }
  // One <text> carries one font-family, so all runs must reference the same embedded font.
  const Font* font = nullptr;
  for (auto* run : text->glyphRuns) {
    if (run->font == nullptr) {
      continue;
    }
    if (font == nullptr) {
      font = run->font;
    } else if (font != run->font) {
      return false;
    }
  }
  // Mixed font sizes across runs cannot be expressed in a single <text> element either: the
  // glyph positions on the run are pre-shaped at each run's own size, but <text font-size>
  // is single-valued and forces the renderer to scale all glyphs uniformly. Falling back to
  // writeTextAsPath emits one <path> per glyph at the correct authored size.
  float referenceSize = -1.0f;
  for (auto* run : text->glyphRuns) {
    if (run->fontSize <= 0.0f) {
      continue;
    }
    if (referenceSize < 0.0f) {
      referenceSize = run->fontSize;
    } else if (!FloatNearlyEqual(referenceSize, run->fontSize)) {
      return false;
    }
  }
  // Gradient fills cannot be confined to glyph silhouettes in <text> the way they are in
  // background-clip:text in HTML; SVG renders the gradient over the bounding rect and we'd lose
  // visual fidelity. Fall back to writeTextAsPath where each glyph carries its own clipping path.
  if (IsGradientSource(fs.fill ? fs.fill->color : nullptr) ||
      IsGradientSource(fs.stroke ? fs.stroke->color : nullptr)) {
    return false;
  }

  auto renderPos = text->renderPosition();
  if (fs.textBox) {
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }

  // Walk every visible glyph and collect its absolute x/y. Skipping GID 0 (the .notdef
  // sentinel) matches writeTextAsPath / HTMLWriter::writeEmbeddedShapeGlyphsAsFont so a missing
  // glyph never paints a blank box. Glyphs without a positions / xOffsets entry advance by their
  // own width, mirroring the pen WalkGlyphs uses for the outline path.
  std::string puaText;
  std::string xList;
  std::string yList;
  // All runs share `referenceSize` (validated above); fall back to a sane default for the empty
  // / zero-fontSize edge case so the <text font-size> attribute is always populated.
  float fontSize = referenceSize > 0.0f ? referenceSize : 12.0f;
  for (auto* run : text->glyphRuns) {
    float scale = 1.0f;
    if (run->font != nullptr && run->font->unitsPerEm > 0) {
      scale = run->fontSize / static_cast<float>(run->font->unitsPerEm);
    }
    float currentX = run->x;
    for (size_t i = 0; i < run->glyphs.size(); ++i) {
      uint16_t gid = run->glyphs[i];
      if (gid == 0) {
        continue;
      }
      const Glyph* glyph = nullptr;
      auto glyphIndex = static_cast<size_t>(gid) - 1;
      if (run->font != nullptr && glyphIndex < run->font->glyphs.size()) {
        glyph = run->font->glyphs[glyphIndex];
      }
      float gx = run->x;
      float gy = run->y;
      if (i < run->positions.size()) {
        gx += run->positions[i].x;
        gy += run->positions[i].y;
        if (i < run->xOffsets.size()) {
          gx += run->xOffsets[i];
        }
      } else if (i < run->xOffsets.size()) {
        gx += run->xOffsets[i];
      } else {
        gx = currentX;
      }
      if (glyph != nullptr) {
        currentX += glyph->advance * scale;
      }
      gx += renderPos.x;
      gy += renderPos.y;
      if (!puaText.empty()) {
        xList += ' ';
        yList += ' ';
      }
      xList += FloatToString(gx);
      yList += FloatToString(gy);
      AppendUTF8Codepoint(puaText, 0xE000u + (gid - 1u));
    }
  }
  if (puaText.empty()) {
    return false;
  }

  std::string transform = MatrixToSVGTransform(m);
  out.openElement("text");
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  // The WOFF2-generated familyName follows the "pagx-font-<id>" pattern (pure ASCII identifier
  // characters, no whitespace or special characters), which is a valid CSS <custom-ident> and
  // does not need to be quoted. Skipping the quotes also avoids the XMLBuilder turning `'` into
  // `&apos;`, which some non-browser SVG renderers (Inkscape, Preview) handle inconsistently.
  // For any future call site that supplies a non-conforming familyName, fall through to the
  // quoted-and-escaped form so the value cannot break out of its attribute context.
  out.addAttribute("font-family", QuoteFontFamilyIfNeeded(fontResult.familyName));
  out.addAttribute("font-size", FloatToString(fontSize));
  // The embedded font carries the regular face only, so the faux flags have to travel as CSS
  // weight / style or the browser would render the glyphs upright and un-bolded.
  if (text->fauxBold) {
    out.addAttribute("font-weight", "bold");
  }
  if (text->fauxItalic) {
    out.addAttribute("font-style", "italic");
  }
  out.addAttribute("x", xList);
  out.addAttribute("y", yList);
  // Fill / stroke painting via the shared helper. Solid colors only — the gradient fallback above
  // sent the run to writeTextAsPath. shapeBounds is empty because gradients are excluded.
  applyPainters(out, fs, {}, alpha);
  finishTextElement(out, fs, alpha, puaText);
  return true;
}

// ── writeText ───────────────────────────────────────────────────────────────

static TextAnchor SvgAnchorForDirection(TextAnchor anchor, bool rtl) {
  if (!rtl) {
    return anchor;
  }
  if (anchor == TextAnchor::Start) {
    return TextAnchor::End;
  }
  if (anchor == TextAnchor::End) {
    return TextAnchor::Start;
  }
  return anchor;
}

static void WriteSharedTextAttrs(SVGBuilder& out, const Text* text, TextAnchor anchor) {
  // Keep the real family name and map the face style to font-weight/font-style. Appending the
  // style to the family ("Arial Bold") makes browsers treat it as an unknown family and fall back
  // to the regular face, which visibly loses the bold weight.
  bool hasRealBold = text->fontStyle.find("Bold") != std::string::npos;
  bool hasRealItalic = text->fontStyle.find("Italic") != std::string::npos;
  if (!text->fontFamily.empty()) {
    out.addAttribute("font-family", QuoteFontFamilyIfNeeded(text->fontFamily));
  }
  // Use the layout-resolved font size. PAGX layout may shrink a Text internally via
  // a textScale factor to fit dual-axis constraints (e.g. `left`+`right`,
  // `width="100%"`); renderFontSize() carries that factor while fontSize still holds
  // the authored pre-scale value. Emitting the raw size here causes constrained text
  // to overflow its container in viewers. Recover the same scale to apply it to
  // letterSpacing, which the renderer also multiplies by textScale during shaping.
  float effectiveFontSize = text->renderFontSize();
  float textScale = (text->fontSize > 0.0f) ? effectiveFontSize / text->fontSize : 1.0f;
  out.addAttribute("font-size", FloatToString(effectiveFontSize));
  if (text->letterSpacing != 0.0f) {
    out.addAttribute("letter-spacing", FloatToString(text->letterSpacing * textScale));
  }
  if (anchor == TextAnchor::Center) {
    out.addAttribute("text-anchor", "middle");
  } else if (anchor == TextAnchor::End) {
    out.addAttribute("text-anchor", "end");
  }
  if (hasRealBold || text->fauxBold) {
    out.addAttribute("font-weight", "bold");
  }
  if (hasRealItalic || text->fauxItalic) {
    out.addAttribute("font-style", "italic");
  }
}

// Emits writing-mode and text-align-last degradation notes on a <text> element.
// Called inline inside every <text> in writeTextWithLayout / writeText fallback.
static void ApplyTextBoxBodyAttrs(SVGBuilder& out, const TextBox* box) {
  if (box == nullptr) {
    return;
  }
  // CSS writing-mode "vertical-rl" matches PAGX's vertical CJK layout:
  // characters flow top-to-bottom within a column and columns advance
  // right-to-left. The legacy SVG 1.1 keyword "tb" is treated as an alias
  // by modern renderers, but "vertical-rl" is the value defined by CSS
  // Writing Modes Level 3 — browsers (including the WebKit/Blink based
  // renderers used by macOS QuickLook / Preview) follow the modern spec for
  // text-anchor interpretation in inline-axis (vertical) alignment, where
  // "tb" sometimes hits a legacy code path that ignores text-anchor.
  if (box->writingMode == WritingMode::Vertical) {
    out.addAttribute("writing-mode", "vertical-rl");
  }
}

// Counts the number of word boundaries (spaces) in the text for word-spacing calculation.
static int CountWordSpaces(const std::string& text) {
  int count = 0;
  for (char c : text) {
    if (c == ' ') {
      count++;
    }
  }
  return count;
}

// Counts UTF-8 code points in [begin, end). Invalid trailing bytes are ignored.
static size_t CountCodepoints(const std::string& text, size_t begin, size_t end) {
  size_t count = 0;
  size_t i = begin;
  end = std::min(end, text.size());
  while (i < end) {
    auto c = static_cast<unsigned char>(text[i]);
    size_t bytes = 1;
    if (c >= 0xF0) {
      bytes = 4;
    } else if (c >= 0xE0) {
      bytes = 3;
    } else if (c >= 0xC0) {
      bytes = 2;
    }
    if (i + bytes > end) {
      break;
    }
    i += bytes;
    count++;
  }
  return count;
}

// Flattens the horizontal layout-run x positions in logical glyph order. Returns empty when the
// layout data is missing so tab handling can fall back to plain spaces.
static std::vector<float> CollectLayoutGlyphX(const TextLayoutResult& result, const Text* text) {
  auto* mutableText = const_cast<Text*>(text);
  const auto* runs = result.getGlyphRuns(mutableText);
  if (runs == nullptr) {
    return {};
  }
  std::vector<float> xs = {};
  for (const auto& run : *runs) {
    for (const auto& position : run.positions) {
      xs.push_back(position.x);
    }
  }
  return xs;
}

// CJK scripts break between characters without an ASCII space. Justified native text therefore
// needs textLength / lengthAdjust rather than word-spacing.
static bool HasCJKBreakOpportunity(const std::string& text) {
  size_t i = 0;
  int cjkCount = 0;
  while (i < text.size()) {
    auto c = static_cast<unsigned char>(text[i]);
    uint32_t cp = 0;
    size_t bytes = 1;
    if (c < 0x80) {
      cp = c;
    } else if (c < 0xE0) {
      cp = c & 0x1Fu;
      bytes = 2;
    } else if (c < 0xF0) {
      cp = c & 0x0Fu;
      bytes = 3;
    } else {
      cp = c & 0x07u;
      bytes = 4;
    }
    if (i + bytes > text.size()) {
      break;
    }
    for (size_t k = 1; k < bytes; k++) {
      cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
    }
    i += bytes;
    if ((cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0x20000 && cp <= 0x2FFFF)) {
      if (++cjkCount >= 2) {
        return true;
      }
    }
  }
  return false;
}

// The positioning/anchor parameters derived from a TextBox or a standalone Text.
// Computed once by ResolveTextAnchorAndOffset and then consumed per-line by
// writeTextWithLayout.
struct TextAnchoring {
  TextAnchor anchor = TextAnchor::Start;
  float anchorX = 0;
  float offsetY = 0;
  float justifyWidth = 0;  // > 0 only when horizontal-justify is in effect.
};

// Logical-to-physical anchor / align resolution lives in ExporterUtils.h
// (ResolveLogicalAnchor / ResolveLogicalAlign), shared with the PPT exporter.

// Vertical writing mode: textAlign controls the inline axis (vertical),
// paragraphAlign controls the block axis (horizontal, columns right-to-left).
static void ResolveVerticalAnchoring(const Text* text, const TextBox* box,
                                     const TextLayoutResult& layoutResult, TextAnchoring* out) {
  float paddingLeft = box->padding.left;
  float paddingTop = box->padding.top;
  float paddingRight = box->padding.right;
  float paddingBottom = box->padding.bottom;
  float effectiveWidth = EffectiveTextBoxWidth(box);
  float effectiveHeight = EffectiveTextBoxHeight(box);
  auto textBounds = layoutResult.getTextBounds(const_cast<Text*>(text));
  float effectiveFontSize = text->renderFontSize();
  float contentWidth = textBounds.isEmpty() ? effectiveFontSize : textBounds.width;
  float innerWidth = effectiveWidth - paddingLeft - paddingRight;
  float innerHeight =
      (!std::isnan(effectiveHeight)) ? effectiveHeight - paddingTop - paddingBottom : 0;
  // Block axis (horizontal): paragraphAlign positions columns right-to-left.
  // Near = right edge, Far = left edge.
  switch (box->paragraphAlign) {
    case ParagraphAlign::Middle:
      out->anchorX = paddingLeft + (innerWidth + contentWidth) / 2 - effectiveFontSize / 2;
      break;
    case ParagraphAlign::Far:
      out->anchorX = paddingLeft + contentWidth - effectiveFontSize / 2;
      break;
    default:
      out->anchorX = effectiveWidth - paddingRight - effectiveFontSize / 2;
      break;
  }
  // Inline axis (vertical): textAlign positions text top-to-bottom.
  switch (box->textAlign) {
    case TextAlign::Center:
      out->anchor = TextAnchor::Center;
      out->offsetY = paddingTop + innerHeight / 2;
      break;
    case TextAlign::End:
      out->anchor = TextAnchor::End;
      out->offsetY = paddingTop + innerHeight;
      break;
    case TextAlign::Justify:
      // Vertical mode has no textLines — SVG textLength cannot be applied.
      out->anchor = TextAnchor::Start;
      out->offsetY = paddingTop;
      break;
    default:
      out->anchor = TextAnchor::Start;
      out->offsetY = paddingTop;
      break;
  }
}

static void ResolveHorizontalAnchoring(const TextBox* box, bool rtl, TextAnchoring* out) {
  float paddingLeft = box->padding.left;
  float paddingTop = box->padding.top;
  float paddingRight = box->padding.right;
  float effectiveWidth = EffectiveTextBoxWidth(box);
  // Resolve logical Start/End to a physical edge based on paragraph base
  // direction so an RTL paragraph aligns to the right edge for Start (the
  // default) and to the left for End.
  switch (ResolveLogicalAlign(box->textAlign, rtl)) {
    case TextAlign::Center:
      out->anchor = TextAnchor::Center;
      out->anchorX = paddingLeft + (effectiveWidth - paddingLeft - paddingRight) / 2;
      break;
    case TextAlign::End:
      out->anchor = TextAnchor::End;
      out->anchorX = effectiveWidth - paddingRight;
      break;
    case TextAlign::Justify:
      out->anchor = TextAnchor::Start;
      // In an RTL paragraph Start sits on the right edge.
      out->anchorX = rtl ? effectiveWidth - paddingRight : paddingLeft;
      out->justifyWidth = effectiveWidth - paddingLeft - paddingRight;
      break;
    default:
      out->anchor = TextAnchor::Start;
      out->anchorX = paddingLeft;
      break;
  }
  out->offsetY = paddingTop;
}

// The transform matrix passed into writeTextWithLayout already includes
// renderPosition via BuildGroupMatrix, so anchor x/y are in TextBox-local
// coordinates starting from (0,0). Standalone Text (no TextBox) uses the
// element's own anchor / renderPosition directly. `rtl` reflects the
// paragraph base direction (UBA P2/P3) and is only meaningful for horizontal
// writing mode — vertical writing flows top-to-bottom and ignores bidi.
static TextAnchoring ResolveTextAnchorAndOffset(const Text* text, const TextBox* box,
                                                const TextLayoutResult& layoutResult, bool rtl) {
  TextAnchoring out;
  if (box == nullptr) {
    out.anchor = ResolveLogicalAnchor(text->textAnchor, rtl);
    auto renderPos = text->renderPosition();
    out.anchorX = renderPos.x;
    out.offsetY = renderPos.y;
    return out;
  }
  if (box->writingMode == WritingMode::Vertical) {
    ResolveVerticalAnchoring(text, box, layoutResult, &out);
  } else {
    ResolveHorizontalAnchoring(box, rtl, &out);
  }
  return out;
}

// Last non-empty line index for justify last-line detection.
static size_t FindLastNonEmptyLineIndex(const std::string& text,
                                        const std::vector<TextLayoutLineInfo>& lines) {
  size_t lastLineIndex = 0;
  for (size_t li = 0; li < lines.size(); ++li) {
    const auto& info = lines[li];
    if (info.byteStart < info.byteEnd &&
        info.byteEnd - info.byteStart <= text.size() - info.byteStart) {
      lastLineIndex = li;
    }
  }
  return lastLineIndex;
}

void SVGWriter::writeTextWithLayout(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                    const TextLayoutResult& layoutResult, const Matrix& m,
                                    float alpha) {
  auto* mutableText = const_cast<Text*>(text);
  auto* lines = layoutResult.getTextLines(mutableText);

  bool isVertical = fs.textBox && fs.textBox->writingMode == WritingMode::Vertical;
  // Paragraph base direction (UBA P2/P3). Vertical writing flows top-to-bottom
  // and ignores BiDi, so suppress the rtl axis in that case to avoid swapping
  // the column anchor for Hebrew/Arabic vertical layouts.
  bool rtl = !isVertical && HasRTLParagraphBase(text->text);
  TextAnchoring anchoring = ResolveTextAnchorAndOffset(text, fs.textBox, layoutResult, rtl);

  std::string transform = MatrixToSVGTransform(m);

  // Vertical writing mode: SVG <text> does not auto-wrap into columns —
  // writing-mode only orients glyphs along the block axis, it never breaks
  // a long string into multiple columns. The layout already computed
  // per-column geometry — one TextLayoutLineInfo per visible column, with
  // baselineY = -columnX (column left-edge X in content coordinates),
  // lineWidth = maxColumnWidth, and startX = column.height. Columns dropped
  // by overflow="hidden" are absent from the layout result and therefore
  // omitted here automatically. For each column we:
  //   * recover columnX and shift by paddingLeft + columnWidth/2 to land on
  //     the column's true horizontal centre (CSS vertical writing-mode
  //     treats this midpoint as the inline baseline);
  //   * compute the inline-axis (vertical) start y from box->textAlign and
  //     column.height instead of relying on SVG's text-anchor, because
  //     several renderers (incl. Chrome / WebKit) ignore text-anchor in
  //     vertical writing-mode and always treat the position as the inline
  //     start, leaving Center / End-aligned columns overflowing past the
  //     box's bottom edge.
  if (isVertical && lines && !lines->empty()) {
    float effectiveFontSize = text->renderFontSize();
    float paddingLeft = fs.textBox ? fs.textBox->padding.left : 0.0f;
    float paddingTop = fs.textBox ? fs.textBox->padding.top : 0.0f;
    float effectiveHeight =
        fs.textBox ? EffectiveTextBoxHeight(fs.textBox) : std::numeric_limits<float>::quiet_NaN();
    float innerHeight = (!std::isnan(effectiveHeight))
                            ? std::max(0.0f, effectiveHeight - paddingTop -
                                                 (fs.textBox ? fs.textBox->padding.bottom : 0.0f))
                            : 0.0f;
    TextAlign textAlign = fs.textBox ? fs.textBox->textAlign : TextAlign::Start;
    // For Justify, mirror the renderer's per-column behaviour: every column
    // except the last visible (non-empty) one is stretched to fill the box
    // along the inline axis; the last column degrades to Start. Pre-compute
    // that index so the per-column emission can branch on it without an extra
    // pass.
    size_t lastJustifyColumnIdx =
        (textAlign == TextAlign::Justify) ? FindLastNonEmptyLineIndex(text->text, *lines) : 0;
    for (size_t lineIdx = 0; lineIdx < lines->size(); ++lineIdx) {
      const auto& info = (*lines)[lineIdx];
      if (info.byteStart >= info.byteEnd ||
          info.byteEnd - info.byteStart > text->text.size() - info.byteStart) {
        continue;
      }
      std::string columnText = text->text.substr(info.byteStart, info.byteEnd - info.byteStart);
      if (columnText.empty()) {
        continue;
      }
      float columnX = -info.baselineY;
      // Layout fills lineWidth/startX with column geometry; fall back to
      // sensible defaults if either is missing (e.g. degenerate font metric).
      float columnWidth = info.lineWidth > 0 ? info.lineWidth : effectiveFontSize;
      float columnHeight = info.startX > 0 ? info.startX : 0.0f;
      float columnCenterX = paddingLeft + columnX + columnWidth / 2.0f;
      float columnY = paddingTop;
      bool justifyStretch = false;
      if (innerHeight > 0 && columnHeight > 0) {
        switch (textAlign) {
          case TextAlign::Center:
            columnY = paddingTop + (innerHeight - columnHeight) / 2.0f;
            break;
          case TextAlign::End:
            columnY = paddingTop + innerHeight - columnHeight;
            break;
          case TextAlign::Justify:
            // Stretch all non-last columns to fill innerHeight by widening
            // inter-glyph spacing (see textLength emission below). The last
            // visible column degrades to Start, matching the renderer.
            // SVG's lengthAdjust="spacing" distributes the surplus uniformly
            // across every glyph pair, while the renderer concentrates it at
            // UAX#14 break opportunities — visually near-identical for the
            // CJK + Latin mixes vertical justify is used for, and the only
            // portable approximation available without per-glyph <tspan>s.
            columnY = paddingTop;
            if (lineIdx != lastJustifyColumnIdx && innerHeight > columnHeight) {
              justifyStretch = true;
            }
            break;
          case TextAlign::Start:
          default:
            columnY = paddingTop;
            break;
        }
      }
      out.openElement("text");
      if (!transform.empty()) {
        out.addAttribute("transform", transform);
      }
      out.addAttribute("xml:space", "preserve");
      // Suppress the resolved text-anchor here: inline alignment is baked
      // into columnY above, and emitting text-anchor on a vertical <text>
      // either has no effect (Chrome) or shifts glyphs the wrong way
      // (older WebKit), depending on the renderer.
      WriteSharedTextAttrs(out, text, TextAnchor::Start);
      ApplyTextBoxBodyAttrs(out, fs.textBox);
      applyPainters(out, fs, {}, alpha);
      out.addRequiredAttribute("x", columnCenterX);
      out.addRequiredAttribute("y", columnY);
      if (justifyStretch) {
        out.addAttribute("textLength", FloatToString(innerHeight));
        out.addAttribute("lengthAdjust", "spacing");
      }
      finishTextElement(out, fs, alpha, columnText);
    }
    return;
  }

  if (isVertical || !lines || lines->empty()) {
    if (!text->glyphRuns.empty()) {
      // No line layout: the whole string is emitted as one <text>, so a pre-shaped run cannot be
      // segmented into outlines and the viewer re-shapes its characters.
      addWarning(
          "run with GlyphRun data has no line layout; it is re-shaped from its text and the "
          "pre-shaped glyphs are not preserved.");
    }
    // Fallback for: vertical mode with no usable column info (e.g. layout
    // produced nothing), or horizontal mode with no line info. Emit the whole
    // string as one <text>; horizontal mode needs a baseline shift by font
    // size since (x, y) in SVG marks the baseline of the first glyph, not the
    // top of the line box. Vertical fallback keeps offsetY as-is because
    // writing-mode handles the block-flow baseline implicitly.
    out.openElement("text");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addAttribute("xml:space", "preserve");
    if (rtl) {
      out.addAttribute("direction", "rtl");
    }
    WriteSharedTextAttrs(out, text, SvgAnchorForDirection(anchoring.anchor, rtl));
    ApplyTextBoxBodyAttrs(out, fs.textBox);
    applyPainters(out, fs, {}, alpha);
    out.addRequiredAttribute("x", anchoring.anchorX);
    out.addRequiredAttribute(
        "y", isVertical ? anchoring.offsetY : anchoring.offsetY + text->renderFontSize());
    finishTextElement(out, fs, alpha, text->text);
    return;
  }

  size_t lastLineIndex =
      anchoring.justifyWidth > 0 ? FindLastNonEmptyLineIndex(text->text, *lines) : 0;

  for (size_t lineIdx = 0; lineIdx < lines->size(); ++lineIdx) {
    auto& lineInfo = (*lines)[lineIdx];
    if (lineInfo.byteStart >= lineInfo.byteEnd) {
      continue;
    }
    std::string lineText =
        text->text.substr(lineInfo.byteStart, lineInfo.byteEnd - lineInfo.byteStart);
    if (lineText.empty()) {
      continue;
    }
    out.openElement("text");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addAttribute("xml:space", "preserve");
    if (rtl) {
      out.addAttribute("direction", "rtl");
    }
    WriteSharedTextAttrs(out, text, SvgAnchorForDirection(anchoring.anchor, rtl));
    ApplyTextBoxBodyAttrs(out, fs.textBox);
    applyPainters(out, fs, {}, alpha);
    out.addRequiredAttribute("x", anchoring.anchorX);
    out.addRequiredAttribute("y", anchoring.offsetY + lineInfo.baselineY);
    if (anchoring.justifyWidth > 0 && lineIdx != lastLineIndex) {
      int spaceCount = CountWordSpaces(lineText);
      if (spaceCount > 0) {
        float extraSpace = anchoring.justifyWidth - lineInfo.lineWidth;
        float wordSpacing = extraSpace / static_cast<float>(spaceCount);
        out.addAttribute("word-spacing", FloatToString(wordSpacing));
      }
    }
    finishTextElement(out, fs, alpha, lineText);
  }
}

// One "run" inside a rich TextBox: a Text together with the Fill and Stroke
// painters that apply to it. Mirrors PPTWriter::RichTextRun so container-mode
// TextBox reproduces per-run fill/stroke pairing. Walked by the shared
// CollectRichTextRuns template in ExporterUtils.h.
namespace {
struct SVGRichTextRun {
  const Text* text = nullptr;
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
  float alpha = 1.0f;
  Matrix transform = {};
};

using TextPaintStyleMap = std::unordered_map<const Text*, std::vector<GlyphPaintStyle>>;

// Applies paint-only TextModifiers to the direct Text siblings of a TextBox. The resolver has
// already baked geometry channels and replaced each paint modifier with an identity clone.
static void CollectTextBoxPaintStyles(const std::vector<Element*>& elements,
                                      TextPaintStyleMap* stylesByText) {
  std::vector<const Text*> texts = {};
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Text) {
      texts.push_back(static_cast<const Text*>(element));
      continue;
    }
    if (element->nodeType() != NodeType::TextModifier) {
      continue;
    }
    auto* modifier = static_cast<const TextModifier*>(element);
    size_t totalGlyphs = 0;
    for (const auto* text : texts) {
      totalGlyphs += TextGlyphCount(*text);
    }
    size_t baseIndex = 0;
    for (const auto* text : texts) {
      auto count = TextGlyphCount(*text);
      auto& styles = (*stylesByText)[text];
      styles.resize(count);
      ApplyTextModifierPaint(*modifier, baseIndex, totalGlyphs, &styles);
      baseIndex += count;
    }
  }
}

struct SVGLineEntry {
  size_t runIndex =
      0;  // The visual line's start x in TextBox coordinates, already alignment-adjusted by the layout.
  // TextLayout records the same value for every Text sharing a line, so this is NOT a per-run
  // advance; a run rendered as glyphs takes its origin from getGlyphRuns() positions instead.
  float startX = 0;
  float baselineY = 0;
  float lineWidth = 0;
  uint32_t byteStart = 0;
  uint32_t byteEnd = 0;
};

// A TextBox run whose Text carries pre-shaped GlyphRun data. Its outlines form a <g>, which cannot
// be a child of <text>, so the run is emitted right after the line's <text> element.
struct SVGGlyphRunEmission {
  const Text* text = nullptr;
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
  float originX = 0;
  float originY = 0;
  float alpha = 1.0f;
  Matrix transform = {};
  const std::vector<GlyphPaintStyle>* styles = nullptr;
};

}  // namespace

void SVGWriter::writeTextBoxGroup(SVGBuilder& out, const TextBox* textBox,
                                  const std::vector<Element*>& elements, const Matrix& transform,
                                  float alpha) {
  auto topLevelFs = CollectFillStroke(elements);
  std::vector<SVGRichTextRun> runs;
  CollectRichTextRuns(elements, topLevelFs.fill, topLevelFs.stroke, Matrix{}, 1.0f, runs);
  if (runs.empty()) {
    return;
  }
  // The box owns line placement, so a per-Text x/y translation has no host in the emitted
  // line/tspan structure. Report the drop instead of leaving a static run.
  for (const auto& run : runs) {
    if (run.text == nullptr || !_animWriter.HasTextPositionAnimates(run.text)) {
      continue;
    }
    addWarning("channels 'x'/'y' on <Text> '" + run.text->id + "' inside TextBox '" + textBox->id +
                   "' are dropped: the box owns line placement.",
               "animation-rejected");
    _rejected = _rejected || _rejectUnsupported || _animationStrict;
  }
  TextPaintStyleMap stylesByText = {};
  CollectTextBoxPaintStyles(elements, &stylesByText);
  std::vector<Text*> mutableTexts;
  mutableTexts.reserve(runs.size());
  for (const auto& run : runs) {
    mutableTexts.push_back(const_cast<Text*>(run.text));
  }

  auto params = MakeTextBoxParams(textBox);
  auto layoutResult =
      TextLayout::Layout(TextLayout::MakeElements(mutableTexts), params, _layoutContext);

  // Collect per-run line metadata from the layout result. Each run may span
  // multiple visual lines (if it contains wrapping or newlines), and multiple
  // runs may share the same visual line (rich text spans on one line).
  bool useLineLayout = textBox->writingMode != WritingMode::Vertical;
  std::vector<SVGLineEntry> lineEntries;
  if (useLineLayout) {
    for (size_t i = 0; i < runs.size(); ++i) {
      auto* mt = const_cast<Text*>(runs[i].text);
      auto* lines = layoutResult.getTextLines(mt);
      if (lines == nullptr) {
        useLineLayout = false;
        lineEntries.clear();
        break;
      }
      for (const auto& li : *lines) {
        if (li.byteStart >= li.byteEnd) {
          continue;
        }
        lineEntries.push_back({i, li.startX, li.baselineY, li.lineWidth, li.byteStart, li.byteEnd});
      }
    }
    if (useLineLayout && lineEntries.empty()) {
      useLineLayout = false;
    }
  }

  if (!useLineLayout) {
    // overflow="hidden" drops lines that do not fit, so an empty line list means every line was
    // clipped away. The fallback below re-emits the whole run, which would draw exactly the lines
    // the layout discarded, so skip the box instead.
    if (textBox->writingMode != WritingMode::Vertical && textBox->overflow == Overflow::Hidden &&
        !std::isnan(EffectiveTextBoxHeight(textBox))) {
      bool hasText = false;
      bool hasEmbedded = false;
      for (const auto& run : runs) {
        hasText = hasText || !run.text->text.empty();
        hasEmbedded = hasEmbedded || !run.text->glyphRuns.empty();
      }
      if (hasText && !hasEmbedded) {
        addWarning("TextBox '" + textBox->id +
                   "' overflow is hidden and every line exceeds its height; nothing is drawn.");
        return;
      }
    }
    // Fallback: vertical writing mode or missing line info — emit per-run independent elements.
    // TextLayout never reports lines for a Text carrying embedded GlyphRuns, so this is the only
    // path such a run can take; emit its outlines here instead of re-shaping its characters.
    for (const auto& run : runs) {
      if (run.text->text.empty() && run.text->glyphRuns.empty()) {
        continue;
      }
      FillStrokeInfo runFs = {};
      runFs.fill = run.fill ? run.fill : topLevelFs.fill;
      runFs.stroke = run.stroke ? run.stroke : topLevelFs.stroke;
      runFs.textBox = textBox;
      if (!run.text->glyphRuns.empty()) {
        // GlyphRun positions are offsets from the run origin, which the outline walker re-adds,
        // so the Text's own position is the origin to pass in.
        auto origin = run.text->renderPosition();
        auto styleIt = stylesByText.find(run.text);
        if (styleIt != stylesByText.end()) {
          writeTextWithGlyphStylesAt(out, run.text, origin.x, origin.y, runFs,
                                     transform * run.transform, alpha * run.alpha, styleIt->second,
                                     {});
          continue;
        }
        if (WriteGlyphGeometry(out, run.text, origin.x, origin.y, runFs, alpha * run.alpha,
                               MatrixToSVGTransform(transform * run.transform))) {
          continue;
        }
        addWarning("TextBox '" + textBox->id +
                   "' has a run with GlyphRun data but no usable glyph outline; the run is "
                   "dropped.");
        continue;
      }
      writeTextWithLayout(out, run.text, runFs, layoutResult, transform, alpha * run.alpha);
    }
    return;
  }

  // Compute TextBox-level positioning (shared by all lines). TextBox rich-text
  // is always horizontal here (vertical falls back above), so ResolveHorizontalAnchoring
  // gives us anchor/anchorX/offsetY/justifyWidth directly. The TextBox carries a
  // single paragraph, so concatenating run text in source order matches the
  // paragraph-level base direction rule that PAGX's ICU BiDi uses; the helper
  // walks until it hits the first strong directional character.
  std::string combinedText;
  for (const auto& run : runs) {
    combinedText.append(run.text->text);
  }
  bool rtl = HasRTLParagraphBase(combinedText);
  TextAnchoring anchoring;
  ResolveHorizontalAnchoring(textBox, rtl, &anchoring);
  std::string svgTransform = MatrixToSVGTransform(transform);

  // Stable-sort entries by baselineY so that runs from different Text
  // elements sharing the same visual line stay in source order.
  std::stable_sort(lineEntries.begin(), lineEntries.end(), LineEntryBaselineYLess<SVGLineEntry>);
  constexpr float baselineEpsilon = 0.5f;

  // Find the last visual line's baseline for justify last-line detection.
  float lastBaseline = 0;
  if (anchoring.justifyWidth > 0 && !lineEntries.empty()) {
    lastBaseline = lineEntries.back().baselineY;
  }

  // Group entries by visual line (matching baselineY) and emit one <text>
  // per line with <tspan> children for each run fragment.
  std::vector<bool> embeddedEmitted(runs.size(), false);
  size_t i = 0;
  while (i < lineEntries.size()) {
    float baseline = lineEntries[i].baselineY;
    float lineWidth = lineEntries[i].lineWidth;
    bool isLastLine = std::fabs(baseline - lastBaseline) < baselineEpsilon;
    // Count word spaces across all runs on this visual line for word-spacing.
    int totalSpaces = 0;
    std::string lineContent;
    if (anchoring.justifyWidth > 0 && !isLastLine) {
      for (size_t j = i; j < lineEntries.size() &&
                         std::fabs(lineEntries[j].baselineY - baseline) < baselineEpsilon;
           ++j) {
        const auto& e = lineEntries[j];
        std::string t = runs[e.runIndex].text->text.substr(e.byteStart, e.byteEnd - e.byteStart);
        totalSpaces += CountWordSpaces(t);
        lineContent += t;
      }
    }
    out.openElement("text");
    if (!svgTransform.empty()) {
      out.addAttribute("transform", svgTransform);
    }
    out.addAttribute("xml:space", "preserve");
    if (rtl) {
      out.addAttribute("direction", "rtl");
    }
    TextAnchor emitAnchor = anchoring.anchor;
    if (rtl) {
      if (emitAnchor == TextAnchor::Start) {
        emitAnchor = TextAnchor::End;
      } else if (emitAnchor == TextAnchor::End) {
        emitAnchor = TextAnchor::Start;
      }
    }
    if (emitAnchor == TextAnchor::Center) {
      out.addAttribute("text-anchor", "middle");
    } else if (emitAnchor == TextAnchor::End) {
      out.addAttribute("text-anchor", "end");
    }
    ApplyTextBoxBodyAttrs(out, textBox);
    out.addRequiredAttribute("x", anchoring.anchorX);
    out.addRequiredAttribute("y", anchoring.offsetY + baseline);
    if (anchoring.justifyWidth > 0 && !isLastLine) {
      if (totalSpaces > 0) {
        float wordSpacing = (anchoring.justifyWidth - lineWidth) / static_cast<float>(totalSpaces);
        out.addAttribute("word-spacing", FloatToString(wordSpacing));
      } else if (HasCJKBreakOpportunity(lineContent)) {
        out.addRequiredAttribute("textLength", anchoring.justifyWidth);
        out.addAttribute("lengthAdjust", "spacing");
      }
    }
    // xml:space="preserve" keeps every indentation newline before a nested tspan as a visible
    // space, so the text subtree must stay on one line.
    out.beginInline();
    out.closeElementStart();

    std::vector<SVGGlyphRunEmission> glyphRunsOnLine = {};
    while (i < lineEntries.size() &&
           std::fabs(lineEntries[i].baselineY - baseline) < baselineEpsilon) {
      const auto& entry = lineEntries[i];
      const auto& run = runs[entry.runIndex];
      const Fill* effectiveFill = run.fill ? run.fill : topLevelFs.fill;
      const Stroke* effectiveStroke = run.stroke ? run.stroke : topLevelFs.stroke;
      FillStrokeInfo runFs = {};
      runFs.fill = effectiveFill;
      runFs.stroke = effectiveStroke;
      if (!run.text->glyphRuns.empty()) {
        // An embedded run carries its own absolute glyph positions, so the line origin does not
        // apply; the layout positions are used when this Text was also shaped here.
        embeddedEmitted[entry.runIndex] = true;
        SVGGlyphRunEmission emission = {};
        emission.text = run.text;
        emission.fill = effectiveFill;
        emission.stroke = effectiveStroke;
        auto origin = run.text->renderPosition();
        auto* layoutRuns = layoutResult.getGlyphRuns(const_cast<Text*>(run.text));
        if (layoutRuns != nullptr && !layoutRuns->empty() && !(*layoutRuns)[0].positions.empty()) {
          origin.x = (*layoutRuns)[0].positions[0].x;
          origin.y = (*layoutRuns)[0].positions[0].y;
        }
        emission.originX = origin.x;
        emission.originY = origin.y;
        emission.alpha = run.alpha;
        emission.transform = run.transform;
        auto styleIt = stylesByText.find(run.text);
        if (styleIt != stylesByText.end()) {
          emission.styles = &styleIt->second;
        }
        glyphRunsOnLine.push_back(emission);
        ++i;
        continue;
      }
      std::string lineText =
          run.text->text.substr(entry.byteStart, entry.byteEnd - entry.byteStart);
      if (lineText.empty()) {
        ++i;
        continue;
      }
      if (lineText.find('\t') == std::string::npos) {
        out.openElement("tspan");
        WriteSharedTextAttrs(out, run.text, TextAnchor::Start);
        applyPainters(out, runFs, {}, alpha * run.alpha);
        finishTextElement(out, runFs, alpha * run.alpha, lineText);
        ++i;
        continue;
      }
      auto glyphX = CollectLayoutGlyphX(layoutResult, run.text);
      bool mapped = !glyphX.empty() &&
                    glyphX.size() == CountCodepoints(run.text->text, 0, run.text->text.size());
      size_t codepointCursor = CountCodepoints(run.text->text, 0, entry.byteStart);
      size_t segmentStart = 0;
      while (segmentStart <= lineText.size()) {
        auto tabPos = lineText.find('\t', segmentStart);
        std::string segment = lineText.substr(
            segmentStart, tabPos == std::string::npos ? std::string::npos : tabPos - segmentStart);
        bool needsPosition = segmentStart > 0;
        float segmentX = 0;
        bool hasPosition = false;
        if (needsPosition && mapped && codepointCursor < glyphX.size()) {
          segmentX = anchoring.anchorX + glyphX[codepointCursor] - entry.startX;
          hasPosition = true;
        }
        if (needsPosition && !hasPosition) {
          segment = " " + segment;
        }
        out.openElement("tspan");
        if (hasPosition) {
          out.addRequiredAttribute("x", segmentX);
        }
        WriteSharedTextAttrs(out, run.text, TextAnchor::Start);
        applyPainters(out, runFs, {}, alpha * run.alpha);
        finishTextElement(out, runFs, alpha * run.alpha, segment);
        if (tabPos == std::string::npos) {
          break;
        }
        codepointCursor += CountCodepoints(lineText, segmentStart, tabPos) + 1;
        segmentStart = tabPos + 1;
      }
      ++i;
    }
    out.closeElement();
    out.endInline(true);

    for (const auto& emission : glyphRunsOnLine) {
      FillStrokeInfo runFs = {};
      runFs.fill = emission.fill;
      runFs.stroke = emission.stroke;
      if (emission.styles != nullptr) {
        writeTextWithGlyphStylesAt(out, emission.text, emission.originX, emission.originY, runFs,
                                   transform * emission.transform, alpha * emission.alpha,
                                   *emission.styles, {});
      } else if (!WriteGlyphGeometry(out, emission.text, emission.originX, emission.originY, runFs,
                                     alpha * emission.alpha,
                                     MatrixToSVGTransform(transform * emission.transform))) {
        addWarning("TextBox '" + textBox->id +
                   "' has a run with GlyphRun data but no usable glyph outline; the run is "
                   "dropped.");
      }
    }
  }

  // An embedded run whose Text has no characters contributes no line entry, so emit the ones no
  // line consumed instead of dropping them.
  for (size_t r = 0; r < runs.size(); ++r) {
    if (embeddedEmitted[r] || runs[r].text->glyphRuns.empty()) {
      continue;
    }
    FillStrokeInfo runFs = {};
    runFs.fill = runs[r].fill ? runs[r].fill : topLevelFs.fill;
    runFs.stroke = runs[r].stroke ? runs[r].stroke : topLevelFs.stroke;
    auto origin = runs[r].text->renderPosition();
    auto styleIt = stylesByText.find(runs[r].text);
    if (styleIt != stylesByText.end()) {
      writeTextWithGlyphStylesAt(out, runs[r].text, origin.x, origin.y, runFs,
                                 transform * runs[r].transform, alpha * runs[r].alpha,
                                 styleIt->second, {});
      continue;
    }
    if (!WriteGlyphGeometry(out, runs[r].text, origin.x, origin.y, runFs, alpha * runs[r].alpha,
                            MatrixToSVGTransform(transform * runs[r].transform))) {
      addWarning("TextBox '" + textBox->id +
                 "' has a run with GlyphRun data but no usable glyph outline; the run is "
                 "dropped.");
    }
  }
}

void SVGWriter::writeText(SVGBuilder& out, const Text* text, const FillStrokeInfo& fs,
                          const Matrix& m, float alpha) {
  if (text->text.empty()) {
    return;
  }

  if (_convertTextToPath && !text->glyphRuns.empty()) {
    writeTextAsPath(out, text, fs, m, alpha);
    return;
  }

  TextLayoutParams params = fs.textBox ? MakeTextBoxParams(fs.textBox) : MakeStandaloneParams(text);
  auto mutableText = const_cast<Text*>(text);
  auto layoutResult =
      TextLayout::Layout({{mutableText, MakeGlyphParams(mutableText)}}, params, _layoutContext);
  auto* textLines = layoutResult.getTextLines(mutableText);
  if (textLines && !textLines->empty()) {
    writeTextWithLayout(out, text, fs, layoutResult, m, alpha);
    return;
  }

  // Fallback for when TextLayout produces no line info (e.g. empty text after shaping).
  bool isVertical = fs.textBox && fs.textBox->writingMode == WritingMode::Vertical;
  bool rtl = !isVertical && HasRTLParagraphBase(text->text);
  std::string transform = MatrixToSVGTransform(m);
  out.openElement("text");
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.addAttribute("xml:space", "preserve");
  if (rtl) {
    out.addAttribute("direction", "rtl");
  }
  WriteSharedTextAttrs(out, text,
                       SvgAnchorForDirection(ResolveLogicalAnchor(text->textAnchor, rtl), rtl));
  ApplyTextBoxBodyAttrs(out, fs.textBox);
  applyPainters(out, fs, {}, alpha);
  auto renderPos = text->renderPosition();
  out.addAttributeIfNonZero("x", renderPos.x);
  out.addAttributeIfNonZero("y", renderPos.y);
  finishTextElement(out, fs, alpha, text->text);
}

//==============================================================================
// SVGWriter – rasterization fallback for SVG-unsupported features
//==============================================================================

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

SVGWriter::RasterizeResult SVGWriter::rasterizeLayerAsImage(SVGBuilder& out, const Layer* layer) {
  // A closed consumption keeps the layer's real mask/alpha/effect closure; the isolated masked
  // bake below remains for positions the plan cannot close at this output point.
  if (tryClosedLayerConsumption(out, layer)) {
    return RasterizeResult::Baked;
  }
  auto& buildResult = ensureBuildResult();
  auto layerIt = buildResult.layerMap.find(layer);
  if (layerIt == buildResult.layerMap.end() || layerIt->second == nullptr) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has no entry in the LayerBuilder map.",
               "bake-unavailable", SVGDiagnosticAction::Rejected, layer);
    return RasterizeResult::Failed;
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
  // Compute the on-canvas placement bounds in the same coordinate space and with the same
  // scrollRect intersection that RenderMaskedLayer applies internally, so the <image>'s x/y/w/h
  // exactly cover the rasterized PNG's pixel region. Without intersecting scrollRect here the
  // <image> would be placed at the unclipped layer bounds while the PNG carries scrollRect-clipped
  // pixels, leaking transparent borders outside the visible window.
  auto bounds = ComputeRasterizedLayerBoundsInSpace(tgfxLayer, coordinateSpace);
  if (bounds.isEmpty()) {
    if (layer->contents.empty() && layer->children.empty() && layer->composition == nullptr) {
      return RasterizeResult::ValidEmpty;
    }
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has content but reported empty raster bounds.",
               "bake-unavailable", SVGDiagnosticAction::Rejected, layer);
    return RasterizeResult::Failed;
  }
  auto pixelScale = _rasterScale;
  double pixelWidth = std::ceil(static_cast<double>(bounds.width()) * pixelScale);
  double pixelHeight = std::ceil(static_cast<double>(bounds.height()) * pixelScale);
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
               "bake-unavailable", SVGDiagnosticAction::Rejected, layer);
    return RasterizeResult::Failed;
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
    return RasterizeResult::Failed;
  }
  size_t encodedBound = 0;
  if (!GetImagePNGEncodingBound(width, height, &encodedBound)) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' has an unrepresentable PNG encoding bound.",
               "bake-unavailable", SVGDiagnosticAction::Rejected, layer);
    return RasterizeResult::Failed;
  }
  if (_context->budget != nullptr &&
      (!_context->budget->consume(SVGBudgetKind::RasterPixels,
                                  static_cast<size_t>(width) * static_cast<size_t>(height)) ||
       !_context->budget->consume(SVGBudgetKind::EncodedBytes, encodedBound))) {
    addWarning("rasterize failed: layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' exceeds the shared raster budget.",
               "budget-exceeded", SVGDiagnosticAction::Rejected, layer);
    return RasterizeResult::Failed;
  }
  auto pngData = RenderMaskedLayer(&_gpu, buildResult.root, tgfxLayer, coordinateSpace, pixelScale);
  if (!pngData || pngData->size() == 0) {
    addWarning("rasterize failed: PNG bake for layer '" +
                   (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                   "' produced no pixel data.",
               "bake-failed", SVGDiagnosticAction::Rejected, layer);
    return RasterizeResult::Failed;
  }
  if (_context->budget != nullptr && encodedBound > pngData->size()) {
    _context->budget->release(SVGBudgetKind::EncodedBytes, encodedBound - pngData->size());
  }
  std::string href = "data:image/png;base64," + Base64Encode(pngData->bytes(), pngData->size());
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

// Dispatch a single accumulated geometry through the appropriate per-shape
// writer with the given painter applied. Each painter that renders a geometry
// goes through this function so that multi-fill / multi-stroke produces one
// SVG element per painter (overlapping in document order). Mirrors
// PPTWriter::emitGeometryWithFs.
void SVGWriter::emitGeometryWithFs(SVGBuilder& out, const AccumulatedGeometry& entry,
                                   const FillStrokeInfo& fs, float alpha) {
  FillStrokeInfo localFs = fs;
  if (localFs.textBox == nullptr) {
    localFs.textBox = entry.textBox;
  }
  // Animated Group transforms are folded into each descendant element, so the element writers pick
  // them up from this pending slot when they close the element. Scoped to the dispatch so a nested
  // write cannot inherit it.
  _pendingGroupSteps = entry.animatedGroups.empty() ? nullptr : &entry.animatedGroups;
  _pendingStaticTransform = entry.transform;
  _pendingGeometry = entry.element;
  switch (entry.element->nodeType()) {
    case NodeType::Rectangle:
      writeRectangle(out, static_cast<const Rectangle*>(entry.element), localFs, entry.transform,
                     alpha);
      break;
    case NodeType::Ellipse:
      writeEllipse(out, static_cast<const Ellipse*>(entry.element), localFs, entry.transform,
                   alpha);
      break;
    case NodeType::Path:
      writePath(out, static_cast<const Path*>(entry.element), localFs, entry.transform, alpha);
      break;
    case NodeType::Text: {
      auto* text = static_cast<const Text*>(entry.element);
      bool hasTransforms = !entry.glyphTransforms.empty();
      bool hasPositionAnimation = _animWriter.HasTextPositionAnimates(text);
      if (_nativeText && (hasTransforms || !entry.glyphStyles.empty())) {
        addWarning("Text '" + (text->id.empty() ? std::string("(unnamed)") : text->id) +
                       "' uses per-glyph placement or paint; Native mode emits the layout glyphs "
                       "to keep the result correct.",
                   "text-native-fallback", SVGDiagnosticAction::Approximated);
      }
      if (hasPositionAnimation && hasTransforms) {
        addWarning("channels 'x'/'y' on <Text> '" + text->id +
                       "' are dropped: TextPath re-places the glyphs, so a whole-text translation "
                       "does not reproduce the authored result.",
                   "animation-rejected");
        _rejected = _rejected || _rejectUnsupported || _animationStrict;
      }
      bool wrapPosition = hasPositionAnimation && !hasTransforms &&
                          (!text->text.empty() || !text->glyphRuns.empty());
      if (wrapPosition) {
        out.openElement("g");
        out.closeElementStart();
        _animWriter.WriteTextPositionAnimates(out, text);
      }
      bool emitted = false;
      if ((!entry.glyphStyles.empty() || hasTransforms) && !text->glyphRuns.empty() &&
          !_animWriter.HasPainterAnimates(localFs.fill, localFs.stroke)) {
        std::vector<GlyphPaintStyle> styles = entry.glyphStyles;
        auto glyphCount = TextGlyphCount(*text);
        if (styles.size() != glyphCount) {
          styles.assign(glyphCount, {});
        }
        writeTextWithGlyphStyles(out, text, localFs, entry.transform, alpha, styles,
                                 entry.glyphTransforms);
        emitted = true;
      }
      // Any Text that carries GlyphRun elements is treated as the authoritative
      // geometry: SVG's native <text> can't express arbitrary glyph IDs /
      // per-glyph xOffsets / anchors / rotations / skews / scales, so going
      // through writeText would silently drop everything the GlyphRun specifies
      // and fall back to renderer-driven layout, producing visibly wrong
      // output. This also covers the common case of a Text that keeps its
      // readable `text` for accessibility alongside pre-shaped GlyphRuns.
      // The convertTextToPath flag has the same effect, but only when GlyphRun
      // data is available to walk — without glyphRuns there is no geometry to
      // emit and we must fall back to native text anyway.
      if (!emitted && !_nativeText && !text->glyphRuns.empty()) {
        // Prefer the WOFF2 <text> path when the GlyphRun's font is registered as an embedded
        // vector font: the result is a real <text> element with PUA Unicode characters that
        // browsers / Inkscape / Preview render via the embedded @font-face, preserving text
        // selection, search, and per-character animation. Per-glyph scales / skews and bitmap
        // fonts cannot be expressed in <text>, so writeTextAsFont returns false in those cases
        // and the caller falls back to the SVG <path> outline path below.
        const Font* font = nullptr;
        for (auto* run : text->glyphRuns) {
          if (run->font) {
            font = run->font;
            break;
          }
        }
        // A non-centered alignment needs the glyph outlines: SVG has no stroke-alignment and the
        // doubled stroke must be clipped/masked against the actual glyph geometry.
        bool alignedStroke =
            localFs.stroke != nullptr && localFs.stroke->align != StrokeAlign::Center;
        if (font != nullptr && !alignedStroke) {
          auto it = _context->woff2Fonts.find(font);
          if (it != _context->woff2Fonts.end()) {
            emitted = writeTextAsFont(out, text, localFs, entry.transform, alpha, it->second);
          }
        }
        if (!emitted) {
          writeTextAsPath(out, text, localFs, entry.transform, alpha);
        }
      } else if (!emitted) {
        if (localFs.stroke != nullptr && localFs.stroke->align != StrokeAlign::Center) {
          addWarning("Text '" + (text->id.empty() ? std::string("(unnamed)") : text->id) +
                         "' has no pre-shaped outlines; <text> cannot express stroke alignment, "
                         "so the stroke is centered.",
                     "glyph-stroke-align", SVGDiagnosticAction::Approximated);
          _rejected = _rejected || _rejectUnsupported;
        }
        writeText(out, text, localFs, entry.transform, alpha);
      }
      if (wrapPosition) {
        out.closeElement();
      }
      break;
    }
    default:
      break;
  }
  _pendingGroupSteps = nullptr;
  _pendingGeometry = nullptr;
}

static bool HasNonTextBoxGeometry(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Text:
      case NodeType::Fill:
      case NodeType::Stroke:
      case NodeType::TextModifier:
        break;
      default:
        return true;
    }
  }
  return false;
}

// Walk a single scope's element list, growing `accumulator` with new geometry
// and emitting a copy of every visible geometry whenever a painter is hit.
// `scopeStart` is the index where the current Group's scope begins — painters
// inside this scope can only render entries from [scopeStart, end), enforcing
// the "painters within the group only render geometry accumulated within the
// group" rule while allowing geometry to propagate upward when the scope
// unwinds. Mirrors PPTWriter::processVectorScope.
void SVGWriter::processVectorScope(SVGBuilder& out, const std::vector<Element*>& elements,
                                   const Matrix& transform, float alpha,
                                   const TextBox* parentTextBox,
                                   std::vector<AccumulatedGeometry>& accumulator, size_t scopeStart,
                                   LayerPlacement targetPlacement, bool acceptAnyPlacement,
                                   const std::vector<SVGGroupTransformStep>& groupPath) {
  const TextBox* localTextBox = FindModifierTextBox(elements);
  if (localTextBox == nullptr) {
    localTextBox = parentTextBox;
  }

  for (auto* element : elements) {
    auto type = element->nodeType();
    switch (type) {
      case NodeType::Fill:
      case NodeType::Stroke: {
        FillStrokeInfo painterFs = {};
        LayerPlacement painterPlacement = LayerPlacement::Background;
        if (type == NodeType::Fill) {
          auto* fill = static_cast<const Fill*>(element);
          painterFs.fill = fill;
          painterPlacement = fill->placement;
        } else {
          auto* stroke = static_cast<const Stroke*>(element);
          painterFs.stroke = stroke;
          painterPlacement = stroke->placement;
        }
        // Painters at a non-matching placement do not paint in this pass — geometry still
        // accumulates from prior elements, and the matching pass (background or foreground)
        // will visit this same painter and emit it then. Mirrors the two-pass dispatch in
        // HTMLWriter::writeLayerInner / writeGroup. Mask/clipPath consumers set
        // acceptAnyPlacement to bypass this filter so the geometry is emitted exactly once,
        // matching the renderer's behaviour where masks consume the alpha union of every
        // painter regardless of placement.
        if (!acceptAnyPlacement && painterPlacement != targetPlacement) {
          break;
        }
        // Painters are captured here but emitted after the whole element list has been applied, so
        // a TextModifier that follows the painter still contributes its final paint. Capturing the
        // geometry range at this point keeps the source rule that a painter only draws geometry
        // that already existed when it was applied.
        PendingOutput pending = {};
        pending.kind = PendingOutput::Kind::Paint;
        pending.fs = painterFs;
        pending.begin = scopeStart;
        pending.end = accumulator.size();
        if (_pendingRepeaterCopy != nullptr) {
          pending.copyRepeater = _pendingRepeaterCopy->repeater;
          pending.copyIndex = _pendingRepeaterCopy->copyIndex;
          pending.copyFactor = _pendingRepeaterCopy->factor;
        }
        _pendingOutputs.push_back(std::move(pending));
        break;
      }
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Text: {
        AccumulatedGeometry entry;
        entry.element = element;
        entry.transform = transform;
        entry.alpha = alpha;
        entry.textBox = localTextBox;
        entry.animatedGroups = groupPath;
        if (_pendingRepeaterCopy != nullptr) {
          entry.copyRepeater = _pendingRepeaterCopy->repeater;
          entry.copyIndex = _pendingRepeaterCopy->copyIndex;
          entry.copyFactor = _pendingRepeaterCopy->factor;
        }
        accumulator.push_back(entry);
        break;
      }
      case NodeType::TextBox: {
        auto* tb = static_cast<const TextBox*>(element);
        if (tb->elements.empty()) {
          // Modifier-only TextBox — already captured by FindModifierTextBox above.
          break;
        }
        auto* animatedBox = tb;
        if (auto* source = _resolver.sourceOf(tb);
            source != nullptr && source->nodeType() == NodeType::TextBox) {
          animatedBox = static_cast<const TextBox*>(source);
        }
        Matrix tbMatrix = transform * BuildGroupMatrix(tb);
        float tbAlpha = alpha * tb->alpha;
        std::vector<SVGGroupTransformStep> tbPath = groupPath;
        if (_animWriter.HasGroupAnimates(animatedBox)) {
          tbPath.push_back({animatedBox, transform});
        }
        const std::vector<Element*> innerWalked = resolveIfEnabled(tb->elements);
        // A native TextBox only owns its Text paragraph; non-Text geometry and its painters must
        // go through the same accumulated vector context as any other Group so paint order, extra
        // painters and placement are preserved.
        bool useContext = _convertTextToPath || HasNonTextBoxGeometry(innerWalked);
        if (useContext) {
          // Container TextBox under glyph-path mode: process as its own scope so
          // child Text is added to the accumulator with the box's transform /
          // alpha, and box-level params surface as their textBox. Resolve
          // path modifiers nested inside the box before walking.
          processVectorScope(out, innerWalked, tbMatrix, tbAlpha, tb, accumulator,
                             accumulator.size(), targetPlacement, acceptAnyPlacement, tbPath);
        } else {
          // Native text-box rendering: container TextBox owns its own paragraph
          // shaping and fill/stroke pairing. Don't add its child Text into the
          // surrounding accumulator.
          // The native path emits independent <text>/<tspan> elements with the box transform
          // already baked in, so an animated box needs a wrapper that carries the delta between
          // the animated and static transforms.
          PendingOutput pending = {};
          pending.kind = PendingOutput::Kind::TextBoxGroup;
          pending.textBox = tb;
          pending.elements = innerWalked;
          pending.transform = tbMatrix;
          pending.alpha = tbAlpha;
          pending.parentTransform = transform;
          pending.animatedBox = animatedBox;
          pending.wrapTransform = _animWriter.HasGroupAnimates(animatedBox);
          _pendingOutputs.push_back(std::move(pending));
        }
        break;
      }
      case NodeType::TextModifier: {
        // A paint-only modifier survives ModifierResolver; its geometry channels were already
        // baked into the Text clone. Apply its paint channels to every Text accumulated in this
        // scope so the following painters emit the base/overlay branches.
        auto* modifier = static_cast<const TextModifier*>(element);
        size_t totalGlyphs = 0;
        for (size_t i = scopeStart; i < accumulator.size(); ++i) {
          if (accumulator[i].element->nodeType() == NodeType::Text) {
            totalGlyphs += TextGlyphCount(*static_cast<const Text*>(accumulator[i].element));
          }
        }
        size_t baseIndex = 0;
        for (size_t i = scopeStart; i < accumulator.size(); ++i) {
          auto& entry = accumulator[i];
          if (entry.element->nodeType() != NodeType::Text) {
            continue;
          }
          auto* text = static_cast<const Text*>(entry.element);
          auto count = TextGlyphCount(*text);
          if (entry.glyphStyles.size() != count) {
            entry.glyphStyles.resize(count);
          }
          ApplyTextModifierPaint(*modifier, baseIndex, totalGlyphs, &entry.glyphStyles);
          baseIndex += count;
        }
        break;
      }
      case NodeType::TextPath: {
        // The source TextPath lays out every glyph collected in its scope as one sequence, so
        // forcing alignment across several Text nodes distributes them along the whole path
        // instead of restarting at the first margin for each Text.
        auto* textPath = static_cast<const TextPath*>(element);
        struct ScopeGlyphs {
          size_t entryIndex = 0;
          Matrix inverseTransform = {};
          std::vector<GlyphPlacement> placements = {};
        };
        std::vector<ScopeGlyphs> scopeGlyphs = {};
        std::vector<TextPathGlyphInput> inputs = {};
        bool usable = true;
        for (size_t i = scopeStart; i < accumulator.size() && usable; ++i) {
          const auto& entry = accumulator[i];
          if (entry.element->nodeType() != NodeType::Text) {
            continue;
          }
          Matrix inverse = {};
          if (!TryInvertAffineMatrix(entry.transform, &inverse)) {
            addWarning("TextPath '" + textPath->id +
                           "' spans a singular Text transform; the glyphs are left unplaced.",
                       "text-path-singular", SVGDiagnosticAction::Rejected);
            _rejected = _rejected || _rejectUnsupported || _animationStrict;
            usable = false;
            break;
          }
          auto* text = static_cast<const Text*>(entry.element);
          auto origin = text->renderPosition();
          if (entry.textBox != nullptr) {
            origin.x += entry.textBox->padding.left;
            origin.y += entry.textBox->padding.top;
          }
          ScopeGlyphs glyphs = {};
          glyphs.entryIndex = i;
          glyphs.inverseTransform = inverse;
          glyphs.placements =
              ComputeGlyphPlacements(*text, origin.x, origin.y, entry.glyphTransforms);
          for (const auto& placement : glyphs.placements) {
            Matrix scopeTransform = entry.transform * placement.transform;
            inputs.push_back({scopeTransform, placement.anchor, placement.advance});
          }
          scopeGlyphs.push_back(std::move(glyphs));
        }
        std::vector<Matrix> outputs = {};
        if (usable && !inputs.empty() && ApplyTextPathToGlyphs(*textPath, inputs, &outputs) &&
            outputs.size() == inputs.size()) {
          size_t cursor = 0;
          for (auto& glyphs : scopeGlyphs) {
            auto& entry = accumulator[glyphs.entryIndex];
            auto* text = static_cast<const Text*>(entry.element);
            entry.glyphTransforms.resize(TextGlyphCount(*text));
            for (const auto& placement : glyphs.placements) {
              auto& transform = entry.glyphTransforms[placement.glyphIndex];
              transform.transform = glyphs.inverseTransform * outputs[cursor++];
              transform.valid = true;
            }
          }
        }
        break;
      }
      case NodeType::Group: {
        auto* group = static_cast<const Group*>(element);
        auto* animatedGroup = group;
        if (auto* source = _resolver.sourceOf(group);
            source != nullptr && source->nodeType() == NodeType::Group) {
          animatedGroup = static_cast<const Group*>(source);
        }
        Matrix groupMatrix = transform * BuildGroupMatrix(group);
        float groupAlpha = alpha * group->alpha;
        const Repeater* copyRepeater = nullptr;
        size_t copyIndex = 0;
        bool animatedCopyTransform = false;
        RepeaterCopyContext copyContext = {};
        const RepeaterCopyContext* previousCopy = _pendingRepeaterCopy;
        if (_resolver.repeaterCopyOf(group, &copyRepeater, &copyIndex) &&
            _animWriter.HasRepeaterCopyAnimates(copyRepeater)) {
          if (previousCopy != nullptr) {
            addWarning("nested animated Repeater copies are not supported.", "repeater-copies",
                       SVGDiagnosticAction::Rejected);
            _rejected = true;
            break;
          }
          animatedCopyTransform = _animWriter.HasRepeaterTransformAnimates(copyRepeater);
          copyContext.repeater = copyRepeater;
          copyContext.copyIndex = copyIndex;
          copyContext.factor = _animWriter.RepeaterCopyAlphaAtStart(copyRepeater, copyIndex);
          _pendingRepeaterCopy = &copyContext;
          // The painter applies the copy factor once, so the synthesized group alpha is ignored
          // here instead of being folded into the descendants.
          groupAlpha = alpha;
        }
        std::vector<SVGGroupTransformStep> innerPath = groupPath;
        if (animatedCopyTransform) {
          innerPath.push_back({group, transform, copyRepeater, copyIndex});
        }
        if (_animWriter.HasGroupAnimates(animatedGroup)) {
          innerPath.push_back({animatedGroup, transform});
        }
        const std::vector<Element*> innerWalked = resolveIfEnabled(group->elements);
        processVectorScope(out, innerWalked, groupMatrix, groupAlpha, localTextBox, accumulator,
                           accumulator.size(), targetPlacement, acceptAnyPlacement, innerPath);
        _pendingRepeaterCopy = previousCopy;
        break;
      }
      case NodeType::Repeater:
        // Any Repeater still surviving here means the resolver intentionally
        // erased its scope (copies==0) or the content arrived already
        // flattened; silently skip so the remaining content still renders.
        break;
      default:
        // TextPath, TextModifier, RangeSelector, Polystar (post-resolution
        // should be gone), and unrecognized types fall through silently.
        break;
    }
  }
}

void SVGWriter::flushPendingOutputs(SVGBuilder& out,
                                    const std::vector<AccumulatedGeometry>& accumulator) {
  if (_pendingOutputs.empty()) {
    return;
  }
  auto outputs = std::move(_pendingOutputs);
  _pendingOutputs.clear();
  for (const auto& pending : outputs) {
    if (pending.kind == PendingOutput::Kind::TextBoxGroup) {
      if (pending.wrapTransform) {
        out.openElement("g");
        out.closeElementStart();
        _animWriter.WriteWrapTransformAnimates(out, pending.animatedBox, pending.parentTransform,
                                               pending.transform);
      }
      writeTextBoxGroup(out, pending.textBox, pending.elements, pending.transform, pending.alpha);
      if (pending.wrapTransform) {
        out.closeElement();
      }
      continue;
    }
    for (size_t i = pending.begin; i < pending.end && i < accumulator.size(); ++i) {
      const auto& entry = accumulator[i];
      RepeaterCopyContext copyContext = {};
      const RepeaterCopyContext* previousCopy = _pendingRepeaterCopy;
      if (pending.copyRepeater != nullptr) {
        copyContext.repeater = pending.copyRepeater;
        copyContext.copyIndex = pending.copyIndex;
        copyContext.factor = pending.copyFactor;
        _pendingRepeaterCopy = &copyContext;
      } else if (entry.copyRepeater != nullptr) {
        copyContext.repeater = entry.copyRepeater;
        copyContext.copyIndex = entry.copyIndex;
        copyContext.factor = entry.copyFactor;
        _pendingRepeaterCopy = &copyContext;
      }
      emitGeometryWithFs(out, entry, pending.fs, entry.alpha);
      _pendingRepeaterCopy = previousCopy;
    }
  }
}

void SVGWriter::writeElements(SVGBuilder& out, const std::vector<Element*>& elements,
                              const Matrix& transform, float alpha, const TextBox* parentTextBox,
                              LayerPlacement targetPlacement, bool acceptAnyPlacement,
                              const std::vector<SVGGroupTransformStep>& groupPath) {
  // Bake every path-modifier (Polystar -> Path, Repeater -> grouped copies,
  // TrimPath / RoundCorner / MergePath -> editable Path). Painters, Group,
  // Text, and TextBox pass through unchanged so the accumulator walk below
  // operates on normalized geometry.
  const std::vector<Element*> walked = resolveIfEnabled(elements);

  std::vector<AccumulatedGeometry> accumulator;
  accumulator.reserve(walked.size());
  // A nested write (mask defs) owns its own pending list; the caller's deferred painters stay
  // suspended until its own element list is fully applied.
  auto savedOutputs = std::move(_pendingOutputs);
  _pendingOutputs.clear();
  processVectorScope(out, walked, transform, alpha, parentTextBox, accumulator, /*scopeStart=*/0,
                     targetPlacement, acceptAnyPlacement, groupPath);
  flushPendingOutputs(out, accumulator);
  _pendingOutputs = std::move(savedOutputs);
}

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
// a Rectangle or Ellipse and any Fill / Stroke paint channel qualify; structure-changing modifiers,
// Path point data, Polystar point counts and text still need the authored scope.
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

// A structure modifier recomputes the contour, so the authored scope must keep it even when the
// driven channel sits on a primitive. Trim / RoundCorner / MergePath own those events.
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
    if (variantResult == PreparedWriteResult::Unavailable ||
        variantResult == PreparedWriteResult::Failed) {
      _rejected = true;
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

void SVGWriter::writeLayerTransformTracks(SVGBuilder& out, const Layer* layer) {
  _animWriter.SetTransformExtent(layerTransformExtent(layer));
  _animWriter.WriteLayerTransformAnimates(out, layer);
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
        addWarning("An effective prepared image pattern has no valid decoded resource.",
                   "image-resource-failed", SVGDiagnosticAction::Rejected, layer);
        return PreparedWriteResult::Failed;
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
  if (_preparedGroupSteps == nullptr && HasContentAnimation(_animWriter, layer) &&
      CanUseCompiledTracks(layer->contents) &&
      !HasHostedColorAnimation(_animWriter, layer->contents) && _context->session != nullptr) {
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
  for (const auto& op : snapshot->draws) {
    // An own-geometry draw legitimately carries neither paints nor snapshots. Every painted draw
    // must reach EmitDraw so a missing snapshot fails the 1:1 contract instead of being silently
    // skipped as an empty contribution.
    if (op.paints.empty() && op.paintSnapshots.empty()) {
      continue;
    }
    auto result = emitter.EmitDraw(out, op, alpha, placement);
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
  if (wrapper->nodeType() == NodeType::Text) {
    _animWriter.WriteTextPositionAnimates(out, wrapper);
  } else {
    _animWriter.SetTransformExtent(layerTransformExtent(layer));
    Matrix staticMatrix = BuildGroupMatrix(static_cast<const Group*>(wrapper));
    _animWriter.WriteWrapTransformAnimates(out, wrapper, Matrix{}, staticMatrix);
  }
  auto result = writePreparedContents(out, layer, alpha, placement);
  out.closeElement();
  return result;
}

void SVGWriter::writeLayerContents(SVGBuilder& out, const Layer* layer, const Matrix& transform,
                                   float alpha, LayerPlacement targetPlacement,
                                   bool acceptAnyPlacement) {
  writeElements(out, layer->contents, transform, alpha, nullptr, targetPlacement,
                acceptAnyPlacement);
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
                                  std::vector<Font*>* fonts) {
  for (auto* layer : roots) {
    if (layer == nullptr || !seenLayers->insert(layer).second) {
      continue;
    }
    std::vector<const Text*> texts = {};
    CollectDeepTexts(layer->contents, &texts);
    for (const auto* text : texts) {
      for (const auto* run : text->glyphRuns) {
        if (run != nullptr && run->font != nullptr) {
          fonts->push_back(run->font);
        }
      }
    }
    CollectReachableFonts(layer->children, seenLayers, seenDocs, fonts);
    if (layer->mask != nullptr) {
      std::vector<Layer*> mask = {layer->mask};
      CollectReachableFonts(mask, seenLayers, seenDocs, fonts);
    }
    if (layer->composition != nullptr) {
      CollectReachableFonts(layer->composition->layers, seenLayers, seenDocs, fonts);
    }
    if (layer->externalDoc != nullptr && seenDocs->insert(layer->externalDoc.get()).second) {
      CollectReachableFonts(layer->externalDoc->layers, seenLayers, seenDocs, fonts);
    }
  }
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
    _animWriter.SetLayerContext(_context->initialFrame->LookupLayer(currentScopePath(), layer));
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
  // Note: the SVG feature probe only covers layer->contents; layer styles (including
  // BackgroundBlurStyle and GlassStyle, which SVG has no portable primitive for) are handled
  // separately by the explicit skip in writeStyleList / writeFilterAndStyleDefs.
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
  // baked with the renderer tree, which already applies the flag exactly.
  bool exactStyleBake = !compositePartial && LayerHasExcludeChildEffectsStyle(layer);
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
                       "TextModifier / diamond or conic gradient); PreserveAppearance cannot bake "
                       "without freezing the animation.",
                   "unsupported-feature", SVGDiagnosticAction::Rejected);
        _rejected = true;
        return;
      }
      addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                     "' is animated and uses SVG-unsupported features (TextPath / "
                     "TextModifier / diamond or conic gradient); the layer is kept as "
                     "best-effort vector with those features dropped or downgraded.",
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
                     "' uses SVG-unsupported features (TextPath / TextModifier / diamond "
                     "or conic gradient) and the static policy keeps vector output; emitting as "
                     "best-effort vector with those features dropped or downgraded to radial.",
                 "unsupported-feature", SVGDiagnosticAction::Approximated);
    }
  }

  bool needsGroup = !BuildLayerMatrix(layer).isIdentity() || layer->alpha < 1.0f ||
                    !layer->id.empty() || !layer->filters.empty() || !layer->styles.empty() ||
                    hasValidMask(layer) || !layer->customData.empty() ||
                    layer->blendMode != BlendMode::Normal || layer->hasScrollRect || animated ||
                    !layer->antiAlias;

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

  if (!needsGroup) {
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
  // sit on the same <g> as the mask attribute — otherwise the mask gets
  // dragged along with `left`/`top` and any rotation/scale on the layer,
  // visibly drifting away from where the renderer places it.
  //
  // Solution: when the layer has a mask (alpha/luminance/contour), split into
  // an outer <g> (mask + filter + opacity + blend, NO transform) and an inner
  // <g> (transform + scrollRect clip). For layers without a mask, both sets
  // collapse onto a single <g> as before.
  bool hasMask = hasValidMask(layer);

  out.openElement("g");
  if (hasMask) {
    writeLayerOuterAttributes(out, layer);
  } else {
    writeLayerGroupAttributes(out, layer);
  }

  if (!hasContent) {
    if (animated) {
      out.closeElementStart();
      _animWriter.WriteLayerOuterAnimates(out, layer);
      writeLayerTransformTracks(out, layer);
      out.closeElement();
      return;
    }
    out.closeElementSelfClosing();
    return;
  }

  out.closeElementStart();
  writeFilterStructureAnimates(out);

  if (animated) {
    _animWriter.WriteLayerOuterAnimates(out, layer);
  }

  bool transformAnimated = _animWriter.HasTransformAnimation(layer);

  // Inner <g> carrying the layer's own transform + scrollRect clip. Only
  // emitted when the outer <g> took the mask attribute; otherwise everything
  // already lives on the outer <g>.
  bool needsInnerWrapper =
      hasMask && (!BuildLayerTransform(layer).empty() || layer->hasScrollRect || transformAnimated);
  if (needsInnerWrapper) {
    out.openElement("g");
    writeLayerInnerAttributes(out, layer);
    out.closeElementStart();
    if (transformAnimated) {
      writeLayerTransformTracks(out, layer);
    }
  } else if (transformAnimated) {
    writeLayerTransformTracks(out, layer);
  }

  // When scrollRect is active, wrap all content in an inner <g> that shifts
  // the content by (-scrollRect.x, -scrollRect.y) so that the scroll origin
  // aligns with the viewport's (0,0).
  bool hasScrollOffset =
      layer->hasScrollRect && (layer->scrollRect.x != 0.0f || layer->scrollRect.y != 0.0f);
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

  if (needsInnerWrapper) {
    out.closeElement();
  }

  out.closeElement();
}

void SVGWriter::writeLayerBody(SVGBuilder& out, const Layer* layer, const std::string& layerPath,
                               float perChildAlpha, bool suppressOwnBackground) {
  // The authored element walk is a second interpreter, so only BestEffort may keep it.
  const bool allowAuthoredFallback = !_rejectUnsupported && !_bakeUnsupported;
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
      if (textResult == PreparedWriteResult::Unavailable ||
          textResult == PreparedWriteResult::Failed) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' failed prepared text emission.",
                   "text-animation-track", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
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
      if (preparedResult == PreparedWriteResult::Unavailable) {
        if (!allowAuthoredFallback) {
          addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                         "' cannot be expressed by its prepared draws under the selected policy.",
                     "prepared-draw-unavailable", SVGDiagnosticAction::Rejected, layer);
          _rejected = true;
          return;
        }
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' cannot be expressed by its prepared draws; falling back to authored "
                       "vector emission.",
                   "prepared-draw-fallback", SVGDiagnosticAction::Dropped, layer);
      }
    }
    if (!contentWritten) {
      if (!allowAuthoredFallback) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' has no prepared content under the selected policy.",
                   "prepared-draw-unavailable", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      writeLayerContents(out, layer, {}, perChildAlpha, LayerPlacement::Background);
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
      if (!allowAuthoredFallback) {
        addWarning("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                       "' has no prepared foreground under the selected policy.",
                   "prepared-draw-unavailable", SVGDiagnosticAction::Rejected, layer);
        _rejected = true;
        return;
      }
      writeLayerContents(out, layer, {}, perChildAlpha, LayerPlacement::Foreground);
    }
  }
}

void SVGWriter::writeLayerOuterAttributes(SVGBuilder& out, const Layer* layer) {
  if (!layer->id.empty()) {
    // A composition inlined twice repeats the same layer id; uniquify so the DOM stays valid and a
    // mask / filter reference cannot bind to the wrong instance.
    out.addAttribute("id", _context->uniqueId(layer->id));
  }

  for (const auto& [key, value] : layer->customData) {
    out.addAttribute(("data-" + key).c_str(), value);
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

  if (!_filterVariants.empty()) {
    out.addAttribute("filter", "url(#" + _filterVariants.front().id + ")");
  } else if (!layer->filters.empty() || !layer->styles.empty()) {
    std::string filterId = {};
    if (writeNativeEffectDefs(layer, &filterId) == EffectDefsResult::Unavailable) {
      filterId = writeFilterAndStyleDefs(layer->filters, layer->styles, layer);
    }
    if (!filterId.empty()) {
      out.addAttribute("filter", "url(#" + filterId + ")");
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

void SVGWriter::writeLayerInnerAttributes(SVGBuilder& out, const Layer* layer) {
  // An animated transform is emitted as additive <animateTransform> children, so the static
  // attribute becomes the frame-0 baseline that applies before the timeline starts.
  bool transformAnimated = _animWriter.HasTransformAnimation(layer);
  std::string transform = transformAnimated
                              ? MatrixToSVGTransform(_animWriter.LayerTransformBaseMatrix(layer))
                              : BuildLayerTransform(layer);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }

  // scrollRect clips the layer's content to a viewport rectangle and offsets
  // the content by the scroll origin. SVG natively supports <clipPath> so we
  // emit a vector clip rooted in the layer's own (post-transform) coordinate
  // space — same as the renderer, where ClipScrollRect runs after concat'ing
  // the layer matrix.
  if (layer->hasScrollRect) {
    auto scrollClipId = writeScrollRectClipDef(layer);
    out.addAttribute("clip-path", "url(#" + scrollClipId + ")");
  }
}

void SVGWriter::writeLayerGroupAttributes(SVGBuilder& out, const Layer* layer) {
  // No mask path: outer and inner attributes collapse onto the same <g>. The
  // contour-clip and scrollRect both want `clip-path`, but a no-mask layer
  // never produces a contour clip, so there's no collision here.
  writeLayerOuterAttributes(out, layer);
  writeLayerInnerAttributes(out, layer);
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

std::string SVGExporter::ToSVG(PAGXDocument& doc, const Options& options,
                               std::vector<std::string>* warnings) {
  const SVGBudget budget = ResolveBudget(options.budget);
  auto sharedBudget = std::make_shared<SVGExportBudget>(budget);
  ScopedAllocationBudget sourceBudget(sharedBudget);
  if (!ValidateReachableInput(&doc, options, sharedBudget)) {
    if (warnings != nullptr) {
      warnings->push_back(sharedBudget->failureReason());
    }
    if (options.diagnostics != nullptr) {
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
      options.diagnostics->push_back(std::move(diagnostic));
    }
    return {};
  }
  const auto* effectiveFontConfig =
      options.fontConfig != nullptr ? options.fontConfig : &doc.fontConfig();
  // Layout products belong to this export: the authored nodes keep whatever the host already
  // rendered, and the blocks are detached when this scope ends.
  SVGLayoutOwnership layoutOwnership = {};
  std::unordered_set<const PAGXDocument*> laidOutDocuments = {};
  layoutOwnership.install(&doc, &laidOutDocuments);
  // Export owns a reachable-only layout: unmounted definitions must not be measured or activated.
  doc.applyReachableLayout(effectiveFontConfig);
  bool bakeUnsupported = false;
  bool rejectUnsupported = false;
  switch (options.staticPolicy) {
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
  bool nativeText = options.textMode == SVGTextExportMode::Native;
  // Clamp rasterScale to a sane range. 0 / negative would silently produce a zero-pixel surface
  // (the bake then fails and the exporter falls through to the vector path, contradicting the
  // PreserveAppearance policy). The upper bound keeps `static_cast<int>(ceilf(width * rasterScale))`
  // away from float→int implementation-defined behaviour on huge canvases. Range matches
  // HTMLExportOptions::rasterScale.
  float safeRasterScale = std::clamp(options.rasterScale, 0.01f, 4.0f);
  auto xmlBudget = std::make_shared<SVGBuilder::Budget>();
  xmlBudget->maxOutputBytes = budget.maxOutputBytes;
  xmlBudget->maxGeneratedElements = budget.maxGeneratedElements;
  xmlBudget->maxTagDepth = 512;
  SVGBuilder svg(true, options.indent, 0, 4096, xmlBudget);
  SVGBuilder defs(true, options.indent, 2, 4096, xmlBudget);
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
  context.session = SVGExportSession::Make(&doc, options, warnings, sharedBudget);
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
  if (options.exportAnimation) {
    if (animationPlan != nullptr && animationPlan->rejected()) {
      if (options.diagnostics != nullptr) {
        SVGDiagnostic diagnostic = {};
        diagnostic.reasonCode = "animation-rejected";
        diagnostic.channelOrOutput = "animation";
        diagnostic.outputClass = "none";
        diagnostic.stateSource = "template-static";
        diagnostic.message =
            "animation policy Strict rejected a channel SVG cannot express; nothing is emitted.";
        diagnostic.action = SVGDiagnosticAction::Rejected;
        options.diagnostics->push_back(std::move(diagnostic));
      }
      return {};
    }
  }

  // Backdrop-dependent styles (BackgroundBlurStyle / GlassStyle) sample pixels drawn before the
  // layer. VectorOnly cannot add a replacement bitmap; PreserveAppearance plans closed composite
  // ranges instead of freezing the whole document, while BestEffort keeps the reported vector drop.
  const bool hasBackdropStyles = DocumentHasBackdropStyle(&doc);
  if (hasBackdropStyles && options.staticPolicy == SVGStaticExportPolicy::VectorOnly) {
    if (options.diagnostics != nullptr) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = "backdrop-requires-bake";
      diagnostic.channelOrOutput = "layerStyles";
      diagnostic.outputClass = "none";
      diagnostic.stateSource = "template-static";
      diagnostic.message =
          "backdrop-dependent layer styles need a closed replacement bitmap; the policy "
          "rejected it.";
      diagnostic.action = SVGDiagnosticAction::Rejected;
      options.diagnostics->push_back(std::move(diagnostic));
    }
    return {};
  }

  // Pre-pass: build WOFF2 fonts for embedded vector fonts. Only Font resources whose first glyph
  // carries vector outline data (Glyph.path, no Glyph.image) participate — bitmap CBDT fonts
  // remain on the per-glyph <image> rendering path because per-glyph scales/skews cannot be
  // expressed in a plain SVG <text>. Each generated WOFF2 byte stream is base64-embedded as a
  // `data:font/woff2;base64,...` URI so the SVG remains self-contained, avoiding the external
  // resource directory the HTML exporter writes alongside the document. The id-keyed mapping
  // is consumed by writeText / writeTextAsFont below to decide whether to emit <text> with
  // PUA Unicode characters (WOFF2 path) or the SVG <path> outline path.
  if (options.embedFontsAsWoff2 && !convertTextToPath && !nativeText) {
    // The font encoder consumes image resources through the same session cache as body emission.
    ScopedImageResourceCache woff2Resources(context.session->imageResourceCache(), nullptr, &doc);
    std::vector<Font*> fonts = {};
    std::unordered_set<const PAGXDocument*> visitedDocs = {};
    std::unordered_set<const Layer*> visitedLayers = {};
    CollectReachableFonts(doc.layers, &visitedLayers, &visitedDocs, &fonts);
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
      // entries (or exceeds the PUA capacity), at which point the empty-result branch falls back
      // to the per-glyph rendering path.
      if (font->glyphs[0]->image != nullptr) {
        continue;
      }
      std::string fontId = "f" + std::to_string(context.woff2Fonts.size());
      auto result = BuildWoff2FromFont(font, fontId);
      if (result.woff2Data.empty()) {
        continue;
      }
      result.relativeUrl = "data:font/woff2;base64,";
      result.relativeUrl += Base64Encode(result.woff2Data.data(), result.woff2Data.size());
      context.woff2Fonts[font] = std::move(result);
      context.woff2FontOrder.push_back(font);
    }
  }

  SVGWriter writer(
      &defs, &context, options.indent, convertTextToPath, layoutContext.get(), &doc,
      bakeUnsupported, safeRasterScale, warnings, animationPlan, rejectUnsupported,
      options.exportAnimation && options.animation.policy == SVGAnimationPolicy::Strict,
      options.diagnostics, budget, nativeText, options);

  // Every replacement is rendered before body output, so a failed plan never leaves a
  // half-consumed layer in the emitted document.
  if (hasBackdropStyles && options.staticPolicy == SVGStaticExportPolicy::PreserveAppearance &&
      !writer.prepareClosedCompositeBakes() && writer.rejected()) {
    return {};
  }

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

  SVGBuilder bodyContent(true, options.indent, 1, 4096, xmlBudget);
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
    if (options.diagnostics != nullptr && !failureReason.empty()) {
      SVGDiagnostic diagnostic = {};
      diagnostic.reasonCode = "animation-rejected";
      diagnostic.channelOrOutput = "animation";
      diagnostic.outputClass = "none";
      diagnostic.stateSource = "template-static";
      diagnostic.message = failureReason;
      diagnostic.action = SVGDiagnosticAction::Rejected;
      options.diagnostics->push_back(std::move(diagnostic));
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
      fontFaceRules += "@font-face{font-family:'" + EscapeCssFontFamily(result.familyName) +
                       "';src:url(" + result.relativeUrl + ") format('woff2')}\n";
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
