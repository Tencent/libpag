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
#include <string>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Image.h"

namespace pagx {

/**
 * Per-node color correction parameters live in an Image node's customData, so the format stays
 * neutral: the core neither parses nor validates them. See ImageColorCorrectionParser.cpp for the
 * encoding rules.
 */
constexpr char COLOR_CORRECTION_DATA_KEY[] = "color-correction";

/**
 * Historical marker for parameters encoded into the resource path ("<path>#cc=<key>"). Only read
 * when customData has no key; never written.
 */
constexpr char COLOR_CORRECTION_PATH_MARKER[] = "#cc=";

/**
 * Number of parameters in one color correction value, in declaration order: exposure, contrast,
 * saturation, temperature, tint, highlights, shadows.
 */
constexpr int COLOR_CORRECTION_VALUE_COUNT = 7;

/**
 * Largest magnitude accepted by the reader and the writer. Values beyond it are rejected rather
 * than clamped, so an out-of-range parameter never renders as something the author did not ask
 * for. Only the [-1, 1] range is guaranteed to look right.
 */
constexpr float COLOR_CORRECTION_MAX_VALUE = 8.0f;

/**
 * Result of reading the color correction parameters of one Image node. Inactive and Absent render
 * identically; they are kept apart so a writer that emits empty parameters can be spotted.
 *
 * The values are part of the JS contract (types.ts ColorCorrectionState) and the ranking used to
 * pick the worst state of one path, so they are pinned here and checked below.
 */
enum class ColorCorrectionState {
  Absent = 0,
  Inactive = 1,
  Active = 2,
  Invalid = 3,
  UnsupportedVersion = 4,
};

static_assert(static_cast<int>(ColorCorrectionState::Absent) == 0 &&
                  static_cast<int>(ColorCorrectionState::Inactive) == 1 &&
                  static_cast<int>(ColorCorrectionState::Active) == 2 &&
                  static_cast<int>(ColorCorrectionState::Invalid) == 3 &&
                  static_cast<int>(ColorCorrectionState::UnsupportedVersion) == 4,
              "types.ts ColorCorrectionState and the worst-state ranking depend on these values.");

/**
 * The seven parameters applied to one image.
 */
struct ColorCorrection {
  float exposure = 0;
  float contrast = 0;
  float saturation = 0;
  float temperature = 0;
  float tint = 0;
  float highlights = 0;
  float shadows = 0;

  /**
   * Returns true when at least one parameter is non-zero.
   */
  bool isActive() const;

  /**
   * Returns a locale independent identifier of the parameter set, used as the key of the corrected
   * image of one node. Negative zero is normalized away, so parameter sets that render identically
   * share a key.
   */
  std::string canonical() const;
};

/**
 * Reads the color correction parameters of an Image node. customData is authoritative: when the key
 * is present the historical path suffix is ignored even if the customData value is unusable. The
 * suffix is only consulted when the key is missing.
 * @param image the Image node to read.
 * @param correction receives the parsed parameters when the result is Active or Inactive.
 * @return the parse state; Invalid and UnsupportedVersion mean "render the original image".
 */
ColorCorrectionState ParseColorCorrection(const Image& image, ColorCorrection* correction);

/**
 * Aggregated correction state of a group of Image nodes.
 */
struct ImageCorrectionSummary {
  /**
   * Number of distinct active parameter sets, i.e. corrected textures an injection would add.
   */
  size_t activeVariants = 0;

  /**
   * Worst state among the nodes, using the enum's rendering-priority order. The host reports this
   * so invalid or unsupported parameters remain visible in release builds without LOG output.
   */
  ColorCorrectionState worstState = ColorCorrectionState::Absent;
};

/**
 * Parses every node once and aggregates the active variant count and worst state.
 * @param refs the Image nodes to inspect.
 */
ImageCorrectionSummary SummarizeImageCorrections(const std::vector<ImageNodeRef>& refs);

/**
 * Returns true when at least one of the nodes carries active parameters, i.e. whether decoding the
 * source image is needed at all.
 */
bool HasActiveColorCorrection(const std::vector<ImageNodeRef>& refs);

/**
 * Returns the number of distinct active parameter sets among the nodes. Nodes that share parameters
 * share one corrected image, so this is the number of corrected textures the injection will add.
 */
size_t CountActiveColorCorrections(const std::vector<ImageNodeRef>& refs);

/**
 * Estimates the RGBA8 texture footprint of one corrected image, including its full mip chain.
 * @param width the base-level width in pixels.
 * @param height the base-level height in pixels.
 */
uint64_t EstimateCorrectedTextureBytes(int width, int height);

/**
 * Estimates the combined footprint of all corrected textures of one resource.
 * @param width the source width in pixels; non-finite or non-positive values return zero.
 * @param height the source height in pixels; non-finite or non-positive values return zero.
 * @param variants the number of distinct active parameter sets.
 */
uint64_t EstimateCorrectedBytes(float width, float height, size_t variants);

}  // namespace pagx
