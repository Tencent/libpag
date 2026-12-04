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

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Matrix.h"
#include "pagx/utils/LayerTransformUtils.h"

namespace pagx {

class PAGXDocument;
class TextureFilter;

struct NormalizedTextureFilterParams {
  float sizeX = 0;
  float sizeY = 0;
  float radius = 0;
};

/**
 * Clamps finite TextureFilter values to [0, 100] and replaces non-finite values with the PAGX
 * defaults.
 */
NormalizedTextureFilterParams NormalizeTextureFilterParams(float sizeX, float sizeY, float radius);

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

/**
 * Maps the full uint32 texture seed to a positive integer that is exactly representable by
 * SVG's float seed attribute.
 */
uint32_t TextureSVGSeed(uint32_t seed);

/**
 * Returns the SVG turbulence frequency used to represent a normalized texture cell size.
 */
float TextureSVGFrequency(float size);

/**
 * Parses an unsigned decimal Texture seed without accepting signs, prefixes, whitespace, overflow,
 * or trailing characters.
 */
bool ParseTextureSeed(const std::string& text, uint32_t* seed);

// Returns the symmetric texture displacement margin in layer-local units.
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

}  // namespace pagx
