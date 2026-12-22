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

#include "pagx/SpringEasingParser.h"
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include "pagx/SpringEasingRawMetadata.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"

namespace pagx {

namespace {

const ExactDecimal BOUNCE_LOWER_BOUND = {true, {}, "5"};
const ExactDecimal BOUNCE_UPPER_BOUND = {false, "1", {}};

enum class SpringFloatRange { Bounce, Stiffness, Damping, Mass };

float InvalidSpringValue() {
  return std::numeric_limits<float>::quiet_NaN();
}

bool IsSpringAttributeName(const std::string& name) {
  return name == "springBounce" || name == "springStiffness" || name == "springDamping" ||
         name == "springMass" || name == "springModel";
}

bool HasSpringAttributes(const DOMNode* node) {
  for (const auto& attribute : node->attributes) {
    if (IsSpringAttributeName(attribute.name)) {
      return true;
    }
  }
  return false;
}

std::shared_ptr<const SpringEasingRawDeclaration> MakeRawSpringDeclaration(const DOMNode* node) {
  auto raw = std::make_shared<SpringEasingRawDeclaration>();
  for (const auto& attribute : node->attributes) {
    if (IsSpringAttributeName(attribute.name)) {
      raw->attributes.emplace_back(attribute.name, attribute.value);
    }
  }
  return raw;
}

std::string TrimAsciiWhitespace(const std::string& text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' ||
                         text[begin] == '\r')) {
    ++begin;
  }
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' ||
                         text[end - 1] == '\r')) {
    --end;
  }
  return text.substr(begin, end - begin);
}

bool IsExactDecimalInRange(const ExactDecimal& value, SpringFloatRange range) {
  switch (range) {
    case SpringFloatRange::Bounce:
      return value.CompareTo(BOUNCE_LOWER_BOUND) >= 0 && value.CompareTo(BOUNCE_UPPER_BOUND) <= 0;
    case SpringFloatRange::Stiffness:
    case SpringFloatRange::Mass:
      return value.CompareToZero() > 0;
    case SpringFloatRange::Damping:
      return value.CompareToZero() >= 0;
  }
  return false;
}

bool IsFloatInRange(float value, SpringFloatRange range) {
  if (!std::isfinite(value)) {
    return false;
  }
  switch (range) {
    case SpringFloatRange::Bounce:
      return value >= MinSpringBounce && value <= MaxSpringBounce;
    case SpringFloatRange::Stiffness:
    case SpringFloatRange::Mass:
      return value > 0.0f;
    case SpringFloatRange::Damping:
      return value >= 0.0f;
  }
  return false;
}

const char* SpringRangeErrorMessage(SpringFloatRange range) {
  switch (range) {
    case SpringFloatRange::Bounce:
      return "springBounce must be within [-0.5, 1].";
    case SpringFloatRange::Stiffness:
      return "springStiffness must be greater than 0.";
    case SpringFloatRange::Damping:
      return "springDamping must be greater than or equal to 0.";
    case SpringFloatRange::Mass:
      return "springMass must be greater than 0.";
  }
  return "";
}

std::string InvalidSpringValueMessage(const std::string& text, const char* name) {
  return "Invalid value '" + text + "' for '" + name + "' attribute.";
}

bool ParseSpringFloatAttribute(const DOMNode* node, const char* name, SpringFloatRange range,
                               std::vector<std::string>* errors, float* result) {
  const std::string* text = node->findAttribute(name);
  if (text == nullptr) {
    errors->push_back(std::string("Spring interpolation requires a '") + name +
                      "' attribute for this springModel.");
    *result = InvalidSpringValue();
    return false;
  }
  const std::string trimmed = TrimAsciiWhitespace(*text);
  if (trimmed.empty()) {
    errors->push_back(std::string("Spring attribute '") + name + "' must not be empty.");
    *result = InvalidSpringValue();
    return false;
  }
  ExactDecimal exact = {};
  if (!ParseExactDecimal(trimmed, &exact)) {
    errors->push_back(InvalidSpringValueMessage(*text, name));
    *result = InvalidSpringValue();
    return false;
  }
  float narrowed = 0.0f;
  const auto status = exact.ToFloat(&narrowed);
  if (status != ExactDecimal::ToFloatStatus::Success) {
    *result = InvalidSpringValue();
    switch (status) {
      case ExactDecimal::ToFloatStatus::Underflow:
        errors->push_back("Value '" + *text + "' for '" + name + "' is too small to represent.");
        break;
      case ExactDecimal::ToFloatStatus::Overflow:
        errors->push_back("Value '" + *text + "' for '" + name + "' is out of range.");
        break;
      default:
        errors->push_back(InvalidSpringValueMessage(*text, name));
        break;
    }
    return false;
  }
  if (!IsExactDecimalInRange(exact, range) || !IsFloatInRange(narrowed, range)) {
    errors->push_back(SpringRangeErrorMessage(range));
    *result = InvalidSpringValue();
    return false;
  }
  *result = narrowed;
  return true;
}

// Reads the spring parameters of one keyframe or transition. Invalid declarations keep the
// recognized model and successfully parsed fields, write quiet NaN into failed fields, and retain
// the authored attributes for lossless export.
SpringParsingResult ParseSpringEasing(const DOMNode* node) {
  SpringParsingResult result = {};
  SpringEasing spring = {};
  std::vector<std::string> errors;
  const std::string* modelText = node->findAttribute("springModel");
  if (modelText != nullptr && *modelText != "normalized-v1" && *modelText != "physical-v1") {
    if (modelText->empty()) {
      errors.emplace_back("springModel must not be empty.");
    } else {
      errors.emplace_back("Unsupported springModel '" + *modelText + "'.");
    }
    spring.model = SpringEasingModel::NormalizedV1;
    spring.bounce = InvalidSpringValue();
    result.spring = spring;
    result.raw = MakeRawSpringDeclaration(node);
    result.errors = std::move(errors);
    return result;
  }
  const bool physical = modelText != nullptr && *modelText == "physical-v1";
  spring.model = physical ? SpringEasingModel::PhysicalV1 : SpringEasingModel::NormalizedV1;
  if (!physical) {
    ParseSpringFloatAttribute(node, "springBounce", SpringFloatRange::Bounce, &errors,
                              &spring.bounce);
    if (node->findAttribute("springStiffness") != nullptr ||
        node->findAttribute("springDamping") != nullptr ||
        node->findAttribute("springMass") != nullptr) {
      errors.emplace_back(
          "springStiffness, springDamping and springMass require springModel=\"physical-v1\".");
      spring.bounce = InvalidSpringValue();
    }
  } else {
    const bool hasBounce = node->findAttribute("springBounce") != nullptr;
    if (hasBounce) {
      errors.emplace_back("springBounce requires springModel=\"normalized-v1\".");
    }
    ParseSpringFloatAttribute(node, "springStiffness", SpringFloatRange::Stiffness, &errors,
                              &spring.stiffness);
    ParseSpringFloatAttribute(node, "springDamping", SpringFloatRange::Damping, &errors,
                              &spring.damping);
    ParseSpringFloatAttribute(node, "springMass", SpringFloatRange::Mass, &errors, &spring.mass);
    if (hasBounce) {
      spring.mass = InvalidSpringValue();
    }
  }
  result.spring = spring;
  if (!errors.empty()) {
    result.raw = MakeRawSpringDeclaration(node);
  }
  result.errors = std::move(errors);
  return result;
}

}  // namespace

SpringParsingResult ParseSpringAttributes(const DOMNode* node,
                                          KeyframeInterpolationType interpolation) {
  if (node == nullptr) {
    return {};
  }
  if (interpolation == KeyframeInterpolationType::Spring) {
    return ParseSpringEasing(node);
  }
  if (HasSpringAttributes(node)) {
    SpringParsingResult result = {};
    result.errors.emplace_back("Spring attributes require interpolation=\"spring\".");
    return result;
  }
  return {};
}

}  // namespace pagx
