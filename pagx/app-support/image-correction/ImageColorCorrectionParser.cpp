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

#include "image-correction/ImageColorCorrectionParser.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_set>
#include <utility>

namespace pagx {
namespace {

// customData value format: "<version>:<v0>,<v1>,..."; only version 1 is understood.
constexpr char VALUE_SEPARATOR = ':';
constexpr char FIELD_SEPARATOR = ',';
constexpr char VALUE_VERSION[] = "1";
constexpr char HEX_DIGITS[] = "0123456789abcdef";
// Historical path suffix: seven parameters, each an 8 character hex string of its float bits.
constexpr size_t LEGACY_KEY_LENGTH = COLOR_CORRECTION_VALUE_COUNT * 8;

bool HexDigitValue(char character, uint32_t* value) {
  if (character >= '0' && character <= '9') {
    *value = static_cast<uint32_t>(character - '0');
    return true;
  }
  if (character >= 'a' && character <= 'f') {
    *value = static_cast<uint32_t>(character - 'a' + 10);
    return true;
  }
  if (character >= 'A' && character <= 'F') {
    *value = static_cast<uint32_t>(character - 'A' + 10);
    return true;
  }
  return false;
}

// Parses one decimal float without going through the locale dependent std::strtof. Non-numeric
// spellings such as "nan" or "inf" are rejected here, which is what turns them into Invalid.
bool ParseFloatToken(const std::string& text, float* result) {
  if (text.empty() || result == nullptr) {
    return false;
  }
  size_t index = 0;
  bool negative = false;
  if (text[index] == '+' || text[index] == '-') {
    negative = text[index] == '-';
    ++index;
  }
  double value = 0;
  bool hasDigits = false;
  while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
    value = value * 10 + static_cast<double>(text[index] - '0');
    hasDigits = true;
    ++index;
  }
  if (index < text.size() && text[index] == '.') {
    ++index;
    double scale = 0.1;
    while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
      value += static_cast<double>(text[index] - '0') * scale;
      scale *= 0.1;
      hasDigits = true;
      ++index;
    }
  }
  if (!hasDigits) {
    return false;
  }
  if (index < text.size() && (text[index] == 'e' || text[index] == 'E')) {
    ++index;
    bool expNegative = false;
    if (index < text.size() && (text[index] == '+' || text[index] == '-')) {
      expNegative = text[index] == '-';
      ++index;
    }
    int exponent = 0;
    bool hasExpDigits = false;
    while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
      exponent = exponent * 10 + (text[index] - '0');
      // Cap the exponent before it can overflow: any value that far out is rejected by the
      // magnitude check below anyway.
      if (exponent > 40) {
        return false;
      }
      hasExpDigits = true;
      ++index;
    }
    if (!hasExpDigits) {
      return false;
    }
    value *= std::pow(10.0, expNegative ? -exponent : exponent);
  }
  if (index != text.size()) {
    return false;
  }
  if (negative) {
    value = -value;
  }
  // Reject NaN and Inf from the start: both are unrepresentable as a legal parameter.
  if (!std::isfinite(value)) {
    return false;
  }
  auto floatValue = static_cast<float>(value);
  if (!std::isfinite(floatValue)) {
    return false;
  }
  *result = floatValue;
  return true;
}

bool IsAcceptedValue(float value) {
  return std::fabs(value) <= COLOR_CORRECTION_MAX_VALUE;
}

// Negative zero renders the same as zero but would produce a different cache key, so it is folded
// into zero on read.
float NormalizeZero(float value) {
  return value == 0.0f ? 0.0f : value;
}

void AssignValues(const std::array<float, COLOR_CORRECTION_VALUE_COUNT>& values,
                  ColorCorrection* correction) {
  correction->exposure = values[0];
  correction->contrast = values[1];
  correction->saturation = values[2];
  correction->temperature = values[3];
  correction->tint = values[4];
  correction->highlights = values[5];
  correction->shadows = values[6];
}

ColorCorrectionState ClassifyValues(const std::array<float, COLOR_CORRECTION_VALUE_COUNT>& values) {
  for (auto value : values) {
    if (!IsAcceptedValue(value)) {
      return ColorCorrectionState::Invalid;
    }
  }
  auto correction = ColorCorrection();
  AssignValues(values, &correction);
  return correction.isActive() ? ColorCorrectionState::Active : ColorCorrectionState::Inactive;
}

ColorCorrectionState ParseCustomDataValue(const std::string& text, ColorCorrection* correction) {
  auto separator = text.find(VALUE_SEPARATOR);
  if (separator == std::string::npos) {
    return ColorCorrectionState::Invalid;
  }
  if (text.compare(0, separator, VALUE_VERSION) != 0) {
    return ColorCorrectionState::UnsupportedVersion;
  }
  std::array<float, COLOR_CORRECTION_VALUE_COUNT> values = {};
  size_t fieldIndex = 0;
  size_t fieldStart = separator + 1;
  while (fieldStart <= text.size()) {
    if (fieldIndex == COLOR_CORRECTION_VALUE_COUNT) {
      // More fields than the format defines: the value cannot be interpreted.
      return ColorCorrectionState::Invalid;
    }
    auto fieldEnd = text.find(FIELD_SEPARATOR, fieldStart);
    if (fieldEnd == std::string::npos) {
      fieldEnd = text.size();
    }
    if (!ParseFloatToken(text.substr(fieldStart, fieldEnd - fieldStart), &values[fieldIndex])) {
      return ColorCorrectionState::Invalid;
    }
    values[fieldIndex] = NormalizeZero(values[fieldIndex]);
    ++fieldIndex;
    fieldStart = fieldEnd + 1;
  }
  if (fieldIndex != COLOR_CORRECTION_VALUE_COUNT) {
    return ColorCorrectionState::Invalid;
  }
  auto state = ClassifyValues(values);
  if (state == ColorCorrectionState::Active || state == ColorCorrectionState::Inactive) {
    AssignValues(values, correction);
  }
  return state;
}

bool DecodeHexFloat(const std::string& text, float* result) {
  if (text.size() != 8) {
    return false;
  }
  uint32_t encoded = 0;
  for (auto character : text) {
    uint32_t value = 0;
    if (!HexDigitValue(character, &value)) {
      return false;
    }
    encoded = (encoded << 4) | value;
  }
  std::memcpy(result, &encoded, sizeof(*result));
  return true;
}

ColorCorrectionState ParseLegacyPath(const std::string& filePath, ColorCorrection* correction) {
  auto marker = filePath.rfind(COLOR_CORRECTION_PATH_MARKER);
  if (marker == std::string::npos) {
    return ColorCorrectionState::Absent;
  }
  auto key = filePath.substr(marker + std::strlen(COLOR_CORRECTION_PATH_MARKER));
  if (key.size() != LEGACY_KEY_LENGTH) {
    return ColorCorrectionState::Invalid;
  }
  std::array<float, COLOR_CORRECTION_VALUE_COUNT> values = {};
  for (size_t index = 0; index < COLOR_CORRECTION_VALUE_COUNT; ++index) {
    if (!DecodeHexFloat(key.substr(index * 8, 8), &values[index])) {
      return ColorCorrectionState::Invalid;
    }
    values[index] = NormalizeZero(values[index]);
  }
  auto state = ClassifyValues(values);
  if (state == ColorCorrectionState::Active || state == ColorCorrectionState::Inactive) {
    AssignValues(values, correction);
  }
  return state;
}

}  // namespace

bool ColorCorrection::isActive() const {
  return exposure != 0.0f || contrast != 0.0f || saturation != 0.0f || temperature != 0.0f ||
         tint != 0.0f || highlights != 0.0f || shadows != 0.0f;
}

std::string ColorCorrection::canonical() const {
  const std::array<float, COLOR_CORRECTION_VALUE_COUNT> values = {
      exposure, contrast, saturation, temperature, tint, highlights, shadows};
  std::string key = {};
  key.reserve(COLOR_CORRECTION_VALUE_COUNT * 8);
  for (auto value : values) {
    // Negative zero is folded in here as well, not only on parse: a caller that builds the struct
    // itself must still get the same key for parameter sets that render identically.
    auto normalized = NormalizeZero(value);
    uint32_t encoded = 0;
    std::memcpy(&encoded, &normalized, sizeof(encoded));
    for (int shift = 28; shift >= 0; shift -= 4) {
      key.push_back(HEX_DIGITS[(encoded >> shift) & 0xF]);
    }
  }
  return key;
}

ColorCorrectionState ParseColorCorrection(const Image& image, ColorCorrection* correction) {
  auto correctionValue = ColorCorrection();
  auto iterator = image.customData.find(COLOR_CORRECTION_DATA_KEY);
  auto state = iterator != image.customData.end()
                   ? ParseCustomDataValue(iterator->second, &correctionValue)
                   : ParseLegacyPath(image.filePath, &correctionValue);
  // The header documents `correction` as carrying parameters only for Active/Inactive. Leaving it
  // untouched for Invalid/UnsupportedVersion keeps a caller's previous value instead of silently
  // zeroing it, and both states are rendered from the original image anyway.
  if (correction != nullptr &&
      (state == ColorCorrectionState::Active || state == ColorCorrectionState::Inactive)) {
    *correction = correctionValue;
  }
  return state;
}

ImageCorrectionSummary SummarizeImageCorrections(const std::vector<ImageNodeRef>& refs) {
  ImageCorrectionSummary summary = {};
  std::unordered_set<std::string> activeKeys = {};
  for (const auto& ref : refs) {
    if (ref.image == nullptr) {
      continue;
    }
    auto correction = ColorCorrection();
    const auto state = ParseColorCorrection(*ref.image, &correction);
    if (static_cast<int>(state) > static_cast<int>(summary.worstState)) {
      summary.worstState = state;
    }
    if (state == ColorCorrectionState::Active) {
      activeKeys.insert(correction.canonical());
    }
  }
  summary.activeVariants = activeKeys.size();
  return summary;
}

bool HasActiveColorCorrection(const std::vector<ImageNodeRef>& refs) {
  return SummarizeImageCorrections(refs).activeVariants > 0;
}

size_t CountActiveColorCorrections(const std::vector<ImageNodeRef>& refs) {
  return SummarizeImageCorrections(refs).activeVariants;
}

uint64_t EstimateCorrectedTextureBytes(int width, int height) {
  if (width <= 0 || height <= 0) {
    return 0;
  }
  return static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4 * 4 / 3;
}

uint64_t EstimateCorrectedBytes(float width, float height, size_t variants) {
  // Real exports never come close to this bound. Clamping it keeps the float-to-integer conversions
  // well defined: a non-finite or absurd attribute value would otherwise trap the wasm trunc
  // instruction instead of merely producing a wrong estimate.
  constexpr float MAX_IMAGE_DIMENSION = 65536.0f;
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0f || height <= 0.0f ||
      variants == 0) {
    return 0;
  }
  width = std::min(width, MAX_IMAGE_DIMENSION);
  height = std::min(height, MAX_IMAGE_DIMENSION);
  return EstimateCorrectedTextureBytes(static_cast<int>(width), static_cast<int>(height)) *
         static_cast<uint64_t>(variants);
}

}  // namespace pagx
