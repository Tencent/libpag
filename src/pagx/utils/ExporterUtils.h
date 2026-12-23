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

namespace pagx {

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
class TextureFilter;

struct FillStrokeInfo {
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
  const TextBox* textBox = nullptr;
};

/**
 * Optional per-channel overrides used to evaluate a Group transform at one animation frame. Every
 * pointer is optional; a null pointer falls back to the Group's own field.
 */
struct GroupChannelOverride {
  const Point* position = nullptr;
  const Point* anchor = nullptr;
  const float* rotation = nullptr;
  const float* scaleX = nullptr;
  const float* scaleY = nullptr;
  const float* skew = nullptr;
  const float* skewAxis = nullptr;
};

/**
 * Optional per-channel override used to evaluate a Layer transform at one animation frame. Only the
 * authored `matrix` participates: this exporter's transform model has no rotation / scale / skew /
 * anchor components, so those channels are reported as unsupported by SVGAnimationPlan instead of
 * being silently ignored here.
 */
struct LayerChannelOverride {
  const Matrix* matrix = nullptr;
};

/**
 * Builds a Rect that encloses the double-precision bounds while stored in float fields. The origin
 * rounds outward to float, then width and height round upward from the stored origin to maxX /
 * maxY. Returns false without modifying `out` when the inputs are invalid or the stored
 * x + width / y + height no longer covers the requested max edge.
 */
bool MakeOutwardRect(double minX, double minY, double maxX, double maxY, Rect* out);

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

// Returns the Layer's transform projected to 2D, including the layout position. `override` lets the
// animation exporter evaluate the same transform with the keyframe's matrix substituted; passing
// nullptr reproduces the static transform exactly.
Matrix BuildLayerMatrix(const Layer* layer, const LayerChannelOverride* override = nullptr);

Matrix BuildGroupMatrix(const Group* group, const GroupChannelOverride* override = nullptr);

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

}  // namespace pagx
