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

#include "pagx/svg/SVGTextureFilterUtils.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>
#include "pagx/nodes/TextureFilter.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"

namespace pagx {
namespace {

constexpr const char* kFractalNoise = "fractalNoise";
constexpr const char* kThreeOctaves = "3";
constexpr const char* kRedChannel = "R";
constexpr const char* kGreenChannel = "G";

bool IsFiniteNonNegative(float value) {
  return std::isfinite(value) && value >= 0.0f;
}

bool TextureValuesMatch(float lhs, float rhs) {
  float scale = std::max(1.0f, std::max(std::fabs(lhs), std::fabs(rhs)));
  return std::fabs(lhs - rhs) <= scale * 1.0e-5f;
}

std::string Trim(std::string value) {
  size_t first = 0;
  while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first])) != 0) {
    ++first;
  }
  size_t last = value.size();
  while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1])) != 0) {
    --last;
  }
  if (first == last) {
    return {};
  }
  return value.substr(first, last - first);
}

void AppendWarning(SVGTextureFilterParseResult* result, SVGTextureFilterWarningSource source,
                   const std::string& message) {
  result->warnings.push_back({source, message});
}

// The generic SVG float-list parser is a tolerant scanner. Texture round-trip attributes use this
// variant so malformed tails and surplus values cannot silently change the represented filter.
bool ParseStrictFiniteFloatList(const std::string& text, size_t minCount, size_t maxCount,
                                std::vector<float>* values) {
  if (values == nullptr) {
    return false;
  }
  std::vector<float> parsed = {};
  size_t position = 0;
  while (position < text.size()) {
    while (position < text.size() &&
           std::isspace(static_cast<unsigned char>(text[position])) != 0) {
      ++position;
    }
    if (position >= text.size()) {
      break;
    }
    char* numberEnd = nullptr;
    float value = std::strtof(text.c_str() + position, &numberEnd);
    if (numberEnd == text.c_str() + position || !std::isfinite(value)) {
      return false;
    }
    parsed.push_back(value);
    position = static_cast<size_t>(numberEnd - text.c_str());
    size_t separatorStart = position;
    while (position < text.size() &&
           std::isspace(static_cast<unsigned char>(text[position])) != 0) {
      ++position;
    }
    if (position >= text.size()) {
      break;
    }
    if (text[position] == ',') {
      ++position;
      while (position < text.size() &&
             std::isspace(static_cast<unsigned char>(text[position])) != 0) {
        ++position;
      }
      if (position >= text.size()) {
        return false;
      }
    } else if (position == separatorStart) {
      return false;
    }
  }
  if (parsed.size() < minCount || parsed.size() > maxCount) {
    return false;
  }
  *values = std::move(parsed);
  return true;
}

}  // namespace

static uint32_t TextureSVGSeed(uint32_t seed) {
  seed ^= seed >> 16;
  seed *= 0x7feb352dU;
  seed ^= seed >> 15;
  seed *= 0x846ca68bU;
  seed ^= seed >> 16;
  return 1U + seed % 16777215U;
}

static float TextureSVGFrequency(float size) {
  return std::isfinite(size) && size > 0.0f ? 1.0f / size : 0.0f;
}

static float TextureSVGSize(float frequency) {
  return std::isfinite(frequency) && frequency > 0.0f ? 1.0f / frequency : 0.0f;
}

SVGTextureFilterParams MakeSVGTextureFilterParams(const TextureFilter* filter) {
  SVGTextureFilterParams result = {};
  if (filter == nullptr) {
    return result;
  }
  auto normalized = NormalizeTextureFilterParams(filter->sizeX, filter->sizeY, filter->radius);
  result.sizeX = normalized.sizeX;
  result.sizeY = normalized.sizeY;
  result.radius = normalized.radius;
  result.frequencyX = TextureSVGFrequency(result.sizeX);
  result.frequencyY = TextureSVGFrequency(result.sizeY);
  result.displacementScale =
      result.sizeX > 0.0f && result.sizeY > 0.0f ? 2.0f * result.radius : 0.0f;
  result.seed = filter->seed;
  result.svgSeed = TextureSVGSeed(filter->seed);
  result.clipToShape = filter->clipToShape;
  return result;
}

static std::string ReadAttribute(const std::shared_ptr<DOMNode>& node, const char* name) {
  if (!node) {
    return {};
  }
  auto* value = node->findAttribute(name);
  return value != nullptr ? *value : std::string();
}

bool IsSVGTextureNoiseNode(const std::shared_ptr<DOMNode>& node) {
  return node != nullptr && node->type == DOMNodeType::Element && node->name == "feTurbulence";
}

bool IsSVGTextureDisplacementNode(const std::shared_ptr<DOMNode>& node) {
  return node != nullptr && node->type == DOMNodeType::Element && node->name == "feDisplacementMap";
}

SVGTextureFilterAttributes ReadSVGTextureFilterAttributes(
    const std::shared_ptr<DOMNode>& noise, const std::shared_ptr<DOMNode>& displacement,
    bool clipToShape) {
  SVGTextureFilterAttributes attributes = {};
  attributes.noiseType = ReadAttribute(noise, "type");
  attributes.baseFrequency = ReadAttribute(noise, "baseFrequency");
  attributes.numOctaves = ReadAttribute(noise, "numOctaves");
  attributes.seed = ReadAttribute(noise, "seed");
  attributes.metadataSeed = ReadAttribute(noise, "data-pagx-seed");
  attributes.metadataSizeX = ReadAttribute(noise, "data-pagx-size-x");
  attributes.metadataSizeY = ReadAttribute(noise, "data-pagx-size-y");
  attributes.metadataRadius = ReadAttribute(noise, "data-pagx-radius");
  attributes.displacementScale = ReadAttribute(displacement, "scale");
  attributes.xChannelSelector = ReadAttribute(displacement, "xChannelSelector");
  attributes.yChannelSelector = ReadAttribute(displacement, "yChannelSelector");
  attributes.clipToShape = clipToShape;
  return attributes;
}

SVGTextureFilterParseResult ParseSVGTextureFilterAttributes(
    const SVGTextureFilterAttributes& attributes) {
  SVGTextureFilterParseResult result = {};
  if (Trim(attributes.noiseType) != kFractalNoise || Trim(attributes.numOctaves) != kThreeOctaves ||
      Trim(attributes.xChannelSelector) != kRedChannel ||
      Trim(attributes.yChannelSelector) != kGreenChannel) {
    return result;
  }

  std::vector<float> frequency = {};
  if (!ParseStrictFiniteFloatList(attributes.baseFrequency, 1, 2, &frequency) ||
      !IsFiniteNonNegative(frequency[0]) ||
      (frequency.size() > 1 && !IsFiniteNonNegative(frequency[1]))) {
    AppendWarning(
        &result, SVGTextureFilterWarningSource::Noise,
        "TextureFilter baseFrequency must contain one or two finite non-negative numbers; "
        "filter ignored.");
    return result;
  }

  auto sizeX = TextureSVGSize(frequency[0]);
  auto sizeY = frequency.size() > 1 ? TextureSVGSize(frequency[1]) : sizeX;
  auto sizeXText = Trim(attributes.metadataSizeX);
  auto sizeYText = Trim(attributes.metadataSizeY);
  if (!sizeXText.empty()) {
    float metadataSizeX = 0;
    if (!ParseFiniteFloat(sizeXText, &metadataSizeX)) {
      AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                    "TextureFilter data-pagx-size-x must be a finite number; metadata ignored.");
    } else {
      if (!TextureValuesMatch(metadataSizeX, sizeX)) {
        AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                      "TextureFilter data-pagx-size-x overrides a different "
                      "baseFrequency-derived size.");
      }
      sizeX = metadataSizeX;
    }
  }
  if (!sizeYText.empty()) {
    float metadataSizeY = 0;
    if (!ParseFiniteFloat(sizeYText, &metadataSizeY)) {
      AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                    "TextureFilter data-pagx-size-y must be a finite number; metadata ignored.");
    } else {
      if (!TextureValuesMatch(metadataSizeY, sizeY)) {
        AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                      "TextureFilter data-pagx-size-y overrides a different "
                      "baseFrequency-derived size.");
      }
      sizeY = metadataSizeY;
    }
  }

  float scale = 0.0f;
  auto scaleText = Trim(attributes.displacementScale);
  if (!scaleText.empty() && !ParseFiniteFloat(scaleText, &scale)) {
    AppendWarning(&result, SVGTextureFilterWarningSource::Displacement,
                  "TextureFilter displacement scale must be a finite number; filter ignored.");
    return result;
  }
  auto radius = std::fabs(scale) * 0.5f;
  auto radiusText = Trim(attributes.metadataRadius);
  if (!radiusText.empty()) {
    float metadataRadius = 0;
    if (!ParseFiniteFloat(radiusText, &metadataRadius)) {
      AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                    "TextureFilter data-pagx-radius must be a finite number; metadata ignored.");
    } else {
      // A zero size forces the exported displacement scale to zero, so the standard attributes
      // cannot carry the authored radius of an identity Texture. Metadata owns that radius.
      bool radiusIsIdentityEncoded = (sizeX <= 0.0f || sizeY <= 0.0f) && scale == 0.0f;
      if (!radiusIsIdentityEncoded && !TextureValuesMatch(metadataRadius, radius)) {
        AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                      "TextureFilter data-pagx-radius overrides a different "
                      "displacement-scale radius.");
      }
      radius = metadataRadius;
    }
  }
  if (!std::isfinite(sizeX) || !std::isfinite(sizeY)) {
    AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                  "TextureFilter parameters overflow float range; filter ignored.");
    return result;
  }
  if (!std::isfinite(radius)) {
    AppendWarning(&result, SVGTextureFilterWarningSource::Displacement,
                  "TextureFilter parameters overflow float range; filter ignored.");
    return result;
  }
  auto validation = ValidateTextureFilterParams(sizeX, sizeY, radius);
  if (validation.sizeXClamped || validation.sizeYClamped || validation.radiusClamped) {
    auto source = (validation.sizeXClamped || validation.sizeYClamped || !radiusText.empty())
                      ? SVGTextureFilterWarningSource::Noise
                      : SVGTextureFilterWarningSource::Displacement;
    AppendWarning(&result, source,
                  "TextureFilter parameters were clamped to the supported [0,100] range.");
  }
  result.params.sizeX = validation.params.sizeX;
  result.params.sizeY = validation.params.sizeY;
  result.params.radius = validation.params.radius;
  result.params.frequencyX = TextureSVGFrequency(validation.params.sizeX);
  result.params.frequencyY = TextureSVGFrequency(validation.params.sizeY);
  result.params.displacementScale = validation.params.sizeX > 0.0f && validation.params.sizeY > 0.0f
                                        ? 2.0f * validation.params.radius
                                        : 0.0f;

  uint32_t seed = 0;
  if (!attributes.metadataSeed.empty()) {
    if (!ParseTextureSeed(attributes.metadataSeed, &seed)) {
      if (!attributes.seed.empty() && ParseTextureSeed(attributes.seed, &seed)) {
        AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                      "invalid Texture seed metadata '" + attributes.metadataSeed +
                          "'; using standard seed.");
      } else {
        AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                      "invalid Texture seed '" + attributes.metadataSeed + "'; using 0.");
        seed = 0;
      }
    }
  } else if (!attributes.seed.empty() && !ParseTextureSeed(attributes.seed, &seed)) {
    AppendWarning(&result, SVGTextureFilterWarningSource::Noise,
                  "invalid Texture seed '" + attributes.seed + "'; using 0.");
    seed = 0;
  }
  result.params.seed = seed;
  result.params.svgSeed = TextureSVGSeed(seed);
  result.params.clipToShape = attributes.clipToShape;
  result.matched = true;
  return result;
}

bool IsIdentityAlphaTransfer(const std::shared_ptr<DOMNode>& node) {
  if (!node || node->name != "feComponentTransfer") {
    return false;
  }
  for (auto child = node->getFirstChild(); child != nullptr; child = child->getNextSibling()) {
    if (child->type != DOMNodeType::Element) {
      continue;
    }
    if (child->name != "feFuncR" && child->name != "feFuncG" && child->name != "feFuncB" &&
        child->name != "feFuncA") {
      continue;
    }
    auto* type = child->findAttribute("type");
    if (type != nullptr && Trim(*type) != "identity") {
      return false;
    }
  }
  return true;
}

}  // namespace pagx
