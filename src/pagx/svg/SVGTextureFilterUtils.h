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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "pagx/utils/TextureFilterUtils.h"

namespace pagx {

struct DOMNode;
class TextureFilter;

/**
 * Canonical values shared by the HTML and SVG TextureFilter emitters. Keeping frequency, seed and
 * displacement conversion here prevents the two exporters from drifting when the mapping changes.
 */
struct SVGTextureFilterParams {
  float sizeX = 0;
  float sizeY = 0;
  float radius = 0;
  float frequencyX = 0;
  float frequencyY = 0;
  float displacementScale = 0;
  uint32_t seed = 0;
  uint32_t svgSeed = 0;
  bool clipToShape = false;
};

/**
 * Attribute values read from one feTurbulence plus its consuming feDisplacementMap.
 */
struct SVGTextureFilterAttributes {
  std::string noiseType = {};
  std::string baseFrequency = {};
  std::string numOctaves = {};
  std::string displacementScale = {};
  std::string xChannelSelector = {};
  std::string yChannelSelector = {};
  std::string seed = {};
  std::string metadataSeed = {};
  std::string metadataSizeX = {};
  std::string metadataSizeY = {};
  std::string metadataRadius = {};
  bool clipToShape = false;
};

enum class SVGTextureFilterWarningSource {
  Noise,
  Displacement,
};

struct SVGTextureFilterWarning {
  SVGTextureFilterWarningSource source = SVGTextureFilterWarningSource::Noise;
  std::string message = {};
};

struct SVGTextureFilterParseResult {
  bool matched = false;
  SVGTextureFilterParams params = {};
  std::vector<SVGTextureFilterWarning> warnings = {};
};

/**
 * Converts a PAGX TextureFilter into the values used by the SVG approximation.
 */
SVGTextureFilterParams MakeSVGTextureFilterParams(const TextureFilter* filter);

bool IsSVGTextureNoiseNode(const std::shared_ptr<DOMNode>& node);

bool IsSVGTextureDisplacementNode(const std::shared_ptr<DOMNode>& node);

/**
 * Reads the shared feTurbulence + feDisplacementMap attribute set used by both importers.
 */
SVGTextureFilterAttributes ReadSVGTextureFilterAttributes(
    const std::shared_ptr<DOMNode>& noise, const std::shared_ptr<DOMNode>& displacement,
    bool clipToShape);

/**
 * Validates and converts the feTurbulence/feDisplacementMap attributes understood by both the SVG
 * and HTML importers. Invalid mappings report `matched=false`; recoverable clamps still match and
 * return warning text for the importer-specific diagnostic sink.
 */
SVGTextureFilterParseResult ParseSVGTextureFilterAttributes(
    const SVGTextureFilterAttributes& attributes);

/**
 * Returns true when a feComponentTransfer leaves every channel unchanged. Missing channel entries
 * and an omitted `type` are identity per SVG, while any non-identity transfer function rejects the
 * primitive.
 */
bool IsIdentityAlphaTransfer(const std::shared_ptr<DOMNode>& node);

}  // namespace pagx
