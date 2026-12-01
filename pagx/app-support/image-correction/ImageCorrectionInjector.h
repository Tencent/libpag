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
   * Payload of nodes that are not corrected. An empty pointer clears the runtime image so the node
   * falls back to its own data; a texture channel without embedded data has to pass the source
   * image here instead.
   */
  std::shared_ptr<PAGImage> original = nullptr;

  /**
   * Decoded source image the correction is computed from. A null pointer means this channel cannot
   * correct anything: every active node is reported as degraded rather than rendered uncolorized.
   */
  std::shared_ptr<tgfx::Image> decoded = nullptr;
};

/**
 * Terminal state of one injection. Applied and AppliedWithFallback both overwrite every node;
 * NotApplied leaves every node as it was before the call.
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
 * Overwrites the runtime image of every node in refs in one batch: nodes with active parameters get
 * their corrected image, every other node gets source.original, and nodes sharing one parameter set
 * share one corrected image. Nodes outside refs are untouched, and neither the resource path nor
 * customData is modified.
 *
 * The corrected images are computed for this call only: no cached product of a previous call is
 * reused, so a replaced source image can never be paired with a stale correction.
 * @param refs the nodes to overwrite, typically all Image nodes of one resource.
 * @param source what the nodes fall back to and what the correction is computed from.
 */
InjectResult InjectCorrectedImages(const std::vector<ImageNodeRef>& refs,
                                   const InjectSource& source);

/**
 * Clears the runtime image of every node in refs so they render from their own data again. Used when
 * a texture is evicted; switching quality tiers overwrites the nodes instead of clearing first.
 */
bool ClearInjectedImages(const std::vector<ImageNodeRef>& refs);

}  // namespace pagx
