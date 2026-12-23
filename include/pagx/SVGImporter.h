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

#include <cmath>
#include <memory>
#include <string>
#include "pagx/PAGXDocument.h"

namespace pagx {

/**
 * SVGImporter converts SVG documents to PAGX Document.
 * This importer is independent of tgfx and preserves complete SVG information.
 */
class SVGImporter {
 public:
  struct Options {
    /**
     * If true, unsupported SVG elements are preserved as Unknown nodes.
     */
    bool preserveUnknownElements = false;

    /**
     * If true, <use> references are expanded to actual content.
     */
    bool expandUseReferences = true;

    /**
     * If true, nested transforms are flattened into single matrices.
     */
    bool flattenTransforms = false;

    /**
     * Output dimensions. When both are finite, the imported SVG viewport is uniformly
     * scaled and centered in this box. A single target dimension is ignored.
     */
    float targetWidth = NAN;
    float targetHeight = NAN;

    /**
     * Use the target dimensions as the SVG viewport, as for a CSS-sized image.
     * User units and percentages then follow the SVG's native viewBox mapping.
     */
    bool useTargetAsViewport = false;

    Options() {
    }
  };

  /**
   * Parses an SVG file and creates a PAGX Document.
   */
  static std::shared_ptr<PAGXDocument> Parse(const std::string& filePath,
                                             const Options& options = Options());

  /**
   * Parses SVG data and creates a PAGX Document.
   */
  static std::shared_ptr<PAGXDocument> Parse(const uint8_t* data, size_t length,
                                             const Options& options = Options());

  /**
   * Parses an SVG string and creates a PAGX Document.
   */
  static std::shared_ptr<PAGXDocument> ParseString(const std::string& svgContent,
                                                   const Options& options = Options());
};

}  // namespace pagx
