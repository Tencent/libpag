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

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <vector>
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Matrix.h"
#include "pagx/types/Rect.h"
#include "pagx/utils/LayerTransformUtils.h"

namespace tgfx {
class Path;
}

namespace pagx {

// Kappa value for 90-degree bezier arc approximation: 4 * (sqrt(2) - 1) / 3
inline constexpr float BEZIER_KAPPA = 0.5522847498307936f;

/**
 * Reads one field from an extensible export-options struct. `structSize` describes the readable
 * prefix supplied by the caller; fields outside that prefix use `fallback`. A zero `structSize`
 * makes every field use `fallback`.
 * New exporter option structs that need to remain readable across header versions should opt in
 * by placing a `structSize` field at offset 0 and using this helper for appended fields.
 */
template <typename Options, typename T>
T ReadExportOption(const Options& options, std::size_t offset, T fallback) {
  static_assert(std::is_trivially_copyable<T>::value,
                "Export option fields must be trivially copyable.");
  const std::size_t declaredSize = options.structSize;
  if (declaredSize == 0) {
    return fallback;
  }
  const std::size_t readableSize = declaredSize < sizeof(Options) ? declaredSize : sizeof(Options);
  if (offset > readableSize || sizeof(T) > readableSize - offset) {
    return fallback;
  }
  T value = fallback;
  std::memcpy(&value, reinterpret_cast<const char*>(&options) + offset, sizeof(T));
  return value;
}

class PAGXDocument;
class PathData;
class Rectangle;
class TextureFilter;

struct FillStrokeInfo {
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
  const TextBox* textBox = nullptr;
};

FillStrokeInfo CollectFillStroke(const std::vector<Element*>& contents);

/**
 * Walks `contents` (and recurses through Group / TextBox containers) and returns true as soon as
 * a Fill or Stroke painter with placement == Foreground is found. The exporters use this to
 * decide whether a second painter pass is needed: skipping the foreground pass entirely when no
 * foreground painter exists keeps simple layers terse, but a foreground painter buried inside a
 * Group must still be detected, otherwise its background-pass output is suppressed by the
 * placement filter and its foreground-pass output is suppressed by the missing dispatch.
 */
bool HasForegroundPainter(const std::vector<Element*>& contents);

/**
 * Escapes a font-family value for safe emission inside a CSS declaration wrapped in single
 * quotes (e.g. `font-family:'<escaped>'`) or inside an SVG attribute that already wraps the
 * family name in quotes. Drops control characters and CSS-significant characters that would
 * otherwise let the value escape its quoted context, and backslash-escapes any embedded
 * single-quote / backslash. Empty input yields an empty output.
 *
 * Both HTML and SVG exporters call this so the two pipelines emit identical strings for
 * identical input — the @font-face declaration in particular must match the family-name
 * spelling on every <text>/<span> reference, otherwise the browser cannot resolve the font.
 */
std::string EscapeCssFontFamily(const std::string& family);

// Returns the largest outward texture displacement margin around a unit rectangle, in layer-local
// units.
float TextureFilterOutset(const TextureFilter* filter);

/**
 * Escapes a font-family value for safe emission inside a CSS declaration wrapped in single
 * quotes (e.g. `font-family:'<escaped>'`) or inside an SVG attribute that already wraps the
 * family name in quotes. Drops control characters and CSS-significant characters that would
 * otherwise let the value escape its quoted context, and backslash-escapes any embedded
 * single-quote / backslash. Empty input yields an empty output.
 *
 * Both HTML and SVG exporters call this so the two pipelines emit identical strings for
 * identical input — the @font-face declaration in particular must match the family-name
 * spelling on every <text>/<span> reference, otherwise the browser cannot resolve the font.
 */
std::string EscapeCssFontFamily(const std::string& family);

// Returns the Layer's transform projected to 2D, including the layout position.
Matrix BuildLayerMatrix(const Layer* layer);

Matrix BuildGroupMatrix(const Group* group);

FillRule DetectMaskFillRule(const Layer* maskLayer);

/**
 * Collects every layer referenced through Layer::mask anywhere in `document`, recursing into mask
 * subtrees and both child relations. Such a layer is a clip shape, not content: importers keep its
 * visible flag true for downstream consumers, so exporters cannot rely on the visibility check to
 * skip it.
 */
void CollectMaskReferenceLayers(const PAGXDocument& document,
                                std::unordered_set<const Layer*>* layers);

/**
 * Decomposes the X and Y scale factors of a 2D affine matrix.  The X scale is the
 * length of the (a, b) basis vector; the Y scale is derived from |det(m)| / sx so
 * that sx * sy equals the absolute area scale of the matrix (and sy stays positive
 * even when the matrix is mirrored).  Returns sx = sy = 0 for degenerate matrices.
 */
void DecomposeScale(const Matrix& m, float* sx, float* sy);

/**
 * Returns the four rectangle corner radii in [top-left, top-right, bottom-right, bottom-left]
 * order after negative clamping and the proportional adjacent-edge constraint applied by
 * tgfx::RRect::MakeRectRadii. `width` and `height` are the rendered rectangle dimensions.
 */
std::array<float, 4> ScaledRectangleRadii(const std::array<float, 4>& radii, float width,
                                          float height);

/**
 * Rendered corner parameters of a rectangle after the adjacent-edge constraint applied by
 * tgfx::RRect::MakeRectRadii. `radii` are the scaled corner radii in [top-left, top-right,
 * bottom-right, bottom-left] order and `smoothness` is the effective smoothness in [0, 1].
 */
struct RectangleCornerMetrics {
  std::array<float, 4> radii = {};
  float smoothness = 0.0f;
};

/**
 * Returns the rendered corner radii and effective smoothness for a rectangle at the given rendered
 * size. The smoothness is reduced first and the radii are then scaled down proportionally, matching
 * tgfx::RRect::MakeRectRadii. A non-positive width or height yields zero radii and smoothness.
 */
RectangleCornerMetrics ResolveRectangleCorners(const std::array<float, 4>& radii, float smoothness,
                                               float width, float height);

/**
 * Returns the rendered corner radii and effective smoothness of a Rectangle for the given rendered
 * size.
 */
RectangleCornerMetrics ResolveRectangleCorners(const Rectangle* rect, float width, float height);

/**
 * Returns the four rectangle corner radii with non-finite and negative values replaced by zero.
 */
std::array<float, 4> NormalizedRectangleRadii(const std::array<float, 4>& radii);

/**
 * Returns true when at least one corner radius is positive.
 */
bool HasVisibleRoundness(const std::array<float, 4>& radii);

/**
 * Returns the scaled corner radii of a Rectangle from its resolved roundness for the given
 * rendered size.
 */
std::array<float, 4> ScaledRectangleRadii(const Rectangle* rect, float width, float height);

/**
 * Returns true when all four radii are equal (including all zero).
 */
bool IsUniformRoundness(const std::array<float, 4>& radii);

/**
 * Appends a rounded rectangle contour to `path` in target coordinates. `rect` is the rectangle
 * box and `radii` are the unscaled effective radii in [top-left, top-right, bottom-right,
 * bottom-left] order. Radii are clamped and proportionally scaled like
 * tgfx::RRect::MakeRectRadii. The contour starts at the right edge's upper tangent and walks
 * clockwise (or counter-clockwise when `reversed` is true), matching the native startIndex=2
 * rectangle. When `forceCurves` is true each corner is emitted as a cubic even when its radius is
 * zero so the command structure stays stable for CSS path interpolation.
 */
void AppendRoundedRectPath(PathData* path, const Rect& rect, const std::array<float, 4>& radii,
                           bool reversed, bool forceCurves = false);

/**
 * Parameters of a rounded rectangle contour appended by AppendRoundedRectPath(). The struct keeps
 * the smoothness and animation flags explicit so a caller cannot accidentally pass a smoothness
 * value into a boolean parameter.
 */
struct RoundedRectPath {
  /** The rectangle box in target coordinates. */
  Rect bounds = {};
  /** Unscaled effective corner radii in [top-left, top-right, bottom-right, bottom-left] order. */
  std::array<float, 4> radii = {};
  /** Shared corner smoothness in [0, 1]. The default value 0 produces ordinary rounded corners. */
  float smoothness = 0.0f;
  /** Whether the contour is walked counter-clockwise. */
  bool reversed = false;
  /**
   * Whether to keep a stable command structure for CSS path interpolation. When true and
   * smoothness is positive, every corner always emits three cubic segments, using degenerate
   * segments whenever the current smoothness has no corresponding curve.
   */
  bool forceCurves = false;
};

/**
 * Appends the rounded rectangle contour described by `outline` to `path`. When smoothness is
 * positive and the rendered corner parameters keep a positive effective smoothness, the contour
 * follows tgfx::RRect::MakeRectRadii and tgfx::Path::addRRect with the native startIndex=2 start
 * point. When `outline.forceCurves` is true and smoothness is positive, the command structure is
 * unified to one line plus three cubics per corner so CSS path interpolation stays valid across
 * frames whose effective smoothness changes. The zero-smoothness path keeps its legacy output.
 */
void AppendRoundedRectPath(PathData* path, const RoundedRectPath& outline);

/**
 * Appends the verbs and points of a tgfx path to `path`. Conic segments are converted to a fan of
 * quadratic curves with the same precision used by the modifier resolver.
 */
void AppendPathDataFromTGFX(PathData* path, const tgfx::Path& source);

}  // namespace pagx
