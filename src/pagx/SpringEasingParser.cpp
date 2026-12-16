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
#include <memory>
#include <string>
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"

namespace pagx {

namespace {

const ExactDecimal kBounceLowerBound = {true, {}, "5"};
const ExactDecimal kBounceUpperBound = {false, "1", {}};

enum class SpringFloatRange { Bounce, Stiffness, Damping, Mass };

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

SpringParsingResult MakeInvalidResult(const DOMNode* node, const std::string& error) {
  SpringParsingResult result = {};
  result.spring.valid = false;
  result.raw = MakeRawSpringDeclaration(node);
  result.errors.push_back(error);
  return result;
}

bool IsExactDecimalInRange(const ExactDecimal& value, SpringFloatRange range) {
  switch (range) {
    case SpringFloatRange::Bounce:
      return value.CompareTo(kBounceLowerBound) >= 0 && value.CompareTo(kBounceUpperBound) <= 0;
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
                               std::string* error, float* result) {
  const std::string* text = node->findAttribute(name);
  if (text == nullptr || text->empty()) {
    *error = std::string("Spring interpolation requires a '") + name +
             "' attribute for this springModel.";
    return false;
  }
  ExactDecimal exact = {};
  if (!ParseExactDecimal(TrimAsciiWhitespace(*text), &exact)) {
    *error = InvalidSpringValueMessage(*text, name);
    return false;
  }
  float narrowed = 0.0f;
  if (!exact.ToFloat(&narrowed)) {
    *error = InvalidSpringValueMessage(*text, name);
    return false;
  }
  if (!IsExactDecimalInRange(exact, range)) {
    *error = SpringRangeErrorMessage(range);
    return false;
  }
  if (!IsFloatInRange(narrowed, range)) {
    *error = InvalidSpringValueMessage(*text, name);
    return false;
  }
  *result = narrowed;
  return true;
}

// Reads the spring parameters of one keyframe or transition. Invalid declarations return an
// invalid placeholder spring with the authored attributes retained verbatim.
SpringParsingResult ParseSpringEasing(const DOMNode* node) {
  const std::string* modelText = node->findAttribute("springModel");
  if (modelText != nullptr && *modelText != "normalized-v1" && *modelText != "physical-v1") {
    if (modelText->empty()) {
      return MakeInvalidResult(node, "springModel must not be empty.");
    }
    return MakeInvalidResult(node, "Unsupported springModel '" + *modelText + "'.");
  }
  SpringEasing spring = {};
  const bool physical = modelText != nullptr && *modelText == "physical-v1";
  spring.model = physical ? SpringEasingModel::PhysicalV1 : SpringEasingModel::NormalizedV1;
  std::string error;
  if (!physical) {
    if (node->findAttribute("springStiffness") != nullptr ||
        node->findAttribute("springDamping") != nullptr ||
        node->findAttribute("springMass") != nullptr) {
      return MakeInvalidResult(
          node,
          "springStiffness, springDamping and springMass require springModel=\"physical-v1\".");
    }
    if (!ParseSpringFloatAttribute(node, "springBounce", SpringFloatRange::Bounce, &error,
                                   &spring.bounce)) {
      return MakeInvalidResult(node, error);
    }
    SpringParsingResult result = {};
    result.spring = spring;
    return result;
  }
  if (node->findAttribute("springBounce") != nullptr) {
    return MakeInvalidResult(node, "springBounce requires springModel=\"normalized-v1\".");
  }
  if (!ParseSpringFloatAttribute(node, "springStiffness", SpringFloatRange::Stiffness, &error,
                                 &spring.stiffness)) {
    return MakeInvalidResult(node, error);
  }
  if (!ParseSpringFloatAttribute(node, "springDamping", SpringFloatRange::Damping, &error,
                                 &spring.damping)) {
    return MakeInvalidResult(node, error);
  }
  if (!ParseSpringFloatAttribute(node, "springMass", SpringFloatRange::Mass, &error,
                                 &spring.mass)) {
    return MakeInvalidResult(node, error);
  }
  SpringParsingResult result = {};
  result.spring = spring;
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
    return MakeInvalidResult(node, "Spring attributes require interpolation=\"spring\".");
  }
  return {};
}

}  // namespace pagx
