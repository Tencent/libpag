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
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "image-correction/ImageColorCorrectionParser.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGXDocument.h"
#include "tgfx/core/Image.h"

namespace pagx {

/**
 * Inputs of one injection. Image nodes never modify their own resource, so the caller supplies what
 * the nodes render with when no correction applies and what the correction is computed from.
 */
struct InjectSource {
  /**
   * Fallback payload for active nodes whose correction fails, and the payload assigned to
   * non-active nodes when non-empty. An empty pointer makes failed active nodes render their own
   * data and leaves non-active nodes untouched. Texture channels pass the source image here.
   */
  std::shared_ptr<PAGImage> original = nullptr;

  /**
   * Decoded source image the correction is computed from. It must be sRGB encoded; ICC, Display P3,
   * and other color spaces are not converted by the correction effect. A null pointer means this
   * channel cannot correct anything: every active node is reported as degraded rather than rendered
   * uncolorized.
   */
  std::shared_ptr<tgfx::Image> decoded = nullptr;
};

/**
 * Terminal state of one injection. Applied and AppliedWithFallback both commit every required
 * change; NotApplied leaves every node as it was before the call.
 */
enum class InjectOutcome {
  Applied,
  AppliedWithFallback,
  NotApplied,
};

/**
 * Products of one injection.
 */
struct InjectResult {
  /**
   * Whether the batch reached the nodes. False means the whole batch was rejected and no node was
   * modified.
   */
  bool injected = false;

  /**
   * Nodes that should have been corrected but fell back to the source image.
   */
  std::vector<Image*> degraded = {};

  /**
   * Corrected images produced by this call, keyed by their parameters, together with their total
   * estimated size including the mipmap chain. The caller owns them: it moves them into its cache
   * when the injection applied and drops them otherwise.
   */
  std::unordered_map<std::string, std::shared_ptr<PAGImage>> corrected = {};
  uint64_t correctedBytes = 0;

  InjectOutcome outcome() const;
};

/**
 * Updates the runtime images of refs in one batch: active nodes get their corrected image or the
 * fallback payload, and non-active nodes get source.original when it is non-empty. With an empty
 * original, non-active nodes keep their existing image. Nodes sharing one parameter set share one
 * corrected image. Nodes outside refs are untouched, and neither the resource path nor customData
 * is modified.
 *
 * The corrected images are computed for this call only: no cached product of a previous call is
 * reused, so a replaced source image can never be paired with a stale correction.
 * @param refs the nodes to overwrite, typically all Image nodes of one resource.
 * @param source what the nodes fall back to and what the correction is computed from.
 */
InjectResult InjectCorrectedImages(const std::vector<ImageNodeRef>& refs,
                                   const InjectSource& source);

/**
 * Injects corrections decoded from a byte-loaded source and logs the terminal outcome. Non-active
 * nodes keep their existing runtime images and failed active nodes fall back to Image::data.
 * @param refs all Image nodes of one resource.
 * @param decoded the shared decoded source image.
 * @param stage the caller operation used in logs.
 * @param filePath the resource path used in logs.
 */
InjectResult InjectDecodedCorrection(const std::vector<ImageNodeRef>& refs,
                                     const std::shared_ptr<tgfx::Image>& decoded, const char* stage,
                                     const std::string& filePath);

/**
 * Logs the terminal outcome of one injection.
 * @param stage the caller operation used in logs.
 * @param filePath the resource path used in logs.
 * @param result the injection result to report.
 */
void LogInjectOutcome(const char* stage, const std::string& filePath, const InjectResult& result);

/**
 * Clears the runtime image of every node in refs so they render from their own data again. Used when
 * a texture is evicted; switching quality tiers overwrites the nodes instead of clearing first.
 */
bool ClearInjectedImages(const std::vector<ImageNodeRef>& refs);

/**
 * Clears only nodes with active correction parameters, preserving runtime images on all other
 * nodes. Used when evicting byte-loaded corrections from a path with mixed node states.
 */
bool ClearActiveInjectedImages(const std::vector<ImageNodeRef>& refs);

}  // namespace pagx
