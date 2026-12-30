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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/PAGXChannelValidation.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/Rectangle.h"

namespace pagx {

namespace {

struct RectangleChannelUsage {
  const Rectangle* rect = nullptr;
  std::string target = {};
  bool hasUniformChannel = false;
  int uniformLine = -1;
  std::vector<std::string> cornerChannels = {};
  int cornerLine = -1;
};

bool IsRectangleCornerChannel(const std::string& name) {
  for (const char* channel : RECTANGLE_CORNER_CHANNELS) {
    if (name == channel) {
      return true;
    }
  }
  return false;
}

std::string JoinChannelNames(const std::vector<std::string>& names) {
  std::string joined;
  for (size_t index = 0; index < names.size(); index++) {
    if (index > 0) {
      joined += ", ";
    }
    joined += "'" + names[index] + "'";
  }
  return joined;
}

void AppendValidationError(const std::string& message, int line, std::vector<std::string>* errors,
                           std::vector<PAGXDiagnostic>* diagnostics) {
  if (errors != nullptr) {
    std::string entry = line > 0 ? "line " + std::to_string(line) + ": " + message : message;
    if (std::find(errors->begin(), errors->end(), entry) == errors->end()) {
      errors->push_back(std::move(entry));
    }
  }
  if (diagnostics != nullptr) {
    const int diagnosticLine = line > 0 ? line : -1;
    bool exists = false;
    for (const auto& diagnostic : *diagnostics) {
      if (diagnostic.line == diagnosticLine && diagnostic.message == message) {
        exists = true;
        break;
      }
    }
    if (!exists) {
      diagnostics->push_back({diagnosticLine, message});
    }
  }
}

std::string NormalizeTarget(const std::string& target) {
  if (!target.empty() && target[0] == '@') {
    return target.substr(1);
  }
  return target;
}

RectangleChannelUsage* AddUsage(std::unordered_map<const Rectangle*, RectangleChannelUsage>* usages,
                                const Rectangle* rect, const std::string& target) {
  auto& usage = (*usages)[rect];
  usage.rect = rect;
  if (usage.target.empty()) {
    usage.target = target;
  }
  return &usage;
}

void AddUniformChannel(RectangleChannelUsage* usage, int line) {
  usage->hasUniformChannel = true;
  if (usage->uniformLine <= 0) {
    usage->uniformLine = line;
  }
}

void AddCornerChannel(RectangleChannelUsage* usage, const std::string& name, int line) {
  if (std::find(usage->cornerChannels.begin(), usage->cornerChannels.end(), name) ==
      usage->cornerChannels.end()) {
    usage->cornerChannels.push_back(name);
  }
  if (usage->cornerLine <= 0) {
    usage->cornerLine = line;
  }
}

void CollectAnimationUsages(const PAGXDocument& document,
                            std::unordered_map<const Rectangle*, RectangleChannelUsage>* usages,
                            bool* valid, std::vector<std::string>* errors,
                            std::vector<PAGXDiagnostic>* diagnostics) {
  for (const auto& node : document.nodes) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    const auto* animation = static_cast<const Animation*>(node.get());
    for (const auto* object : animation->objects) {
      if (object == nullptr || object->target.empty()) {
        continue;
      }
      const auto target = NormalizeTarget(object->target);
      auto* targetNode = document.findNode(target);
      if (targetNode == nullptr || targetNode->nodeType() != NodeType::Rectangle) {
        continue;
      }
      auto* rect = static_cast<const Rectangle*>(targetNode);
      auto* usage = AddUsage(usages, rect, target);
      const int objectLine = object->sourceLine > 0 ? object->sourceLine : rect->sourceLine;
      for (const auto* channel : object->channels) {
        if (channel == nullptr) {
          continue;
        }
        const int line = channel->sourceLine > 0 ? channel->sourceLine : objectLine;
        if (channel->name == RECTANGLE_ROUNDNESS_CHANNEL) {
          AddUniformChannel(usage, line);
          continue;
        }
        if (!IsRectangleCornerChannel(channel->name)) {
          continue;
        }
        if (channel->valueType() != ChannelValueType::Float) {
          *valid = false;
          const std::string message = "Rectangle '" + usage->target + "' channel '" +
                                      channel->name + "' must have type 'float'.";
          AppendValidationError(message, line, errors, diagnostics);
        }
        AddCornerChannel(usage, channel->name, line);
      }
    }
  }
}

void CollectDataBindUsages(const PAGXDocument& document, const std::vector<DataBind*>& binds,
                           std::unordered_map<const Rectangle*, RectangleChannelUsage>* usages) {
  for (const auto* bind : binds) {
    if (bind == nullptr || bind->target.empty() || bind->channel.empty()) {
      continue;
    }
    const auto target = NormalizeTarget(bind->target);
    auto* targetNode = document.findNode(target);
    if (targetNode == nullptr || targetNode->nodeType() != NodeType::Rectangle) {
      continue;
    }
    auto* rect = static_cast<const Rectangle*>(targetNode);
    auto* usage = AddUsage(usages, rect, target);
    const int line = bind->sourceLine > 0 ? bind->sourceLine : rect->sourceLine;
    if (bind->channel == RECTANGLE_ROUNDNESS_CHANNEL) {
      AddUniformChannel(usage, line);
    } else if (IsRectangleCornerChannel(bind->channel)) {
      AddCornerChannel(usage, bind->channel, line);
    }
  }
}

std::vector<std::string> StaticCornerChannels(const Rectangle* rect) {
  std::vector<std::string> staticCorners = {};
  if (std::isfinite(rect->topLeftRadius)) {
    staticCorners.emplace_back(RECTANGLE_TOP_LEFT_RADIUS_CHANNEL);
  }
  if (std::isfinite(rect->topRightRadius)) {
    staticCorners.emplace_back(RECTANGLE_TOP_RIGHT_RADIUS_CHANNEL);
  }
  if (std::isfinite(rect->bottomRightRadius)) {
    staticCorners.emplace_back(RECTANGLE_BOTTOM_RIGHT_RADIUS_CHANNEL);
  }
  if (std::isfinite(rect->bottomLeftRadius)) {
    staticCorners.emplace_back(RECTANGLE_BOTTOM_LEFT_RADIUS_CHANNEL);
  }
  return staticCorners;
}

void ValidateUsages(const std::unordered_map<const Rectangle*, RectangleChannelUsage>& usages,
                    bool* valid, std::vector<std::string>* errors,
                    std::vector<PAGXDiagnostic>* diagnostics) {
  for (const auto& entry : usages) {
    const auto& usage = entry.second;
    const auto* rect = usage.rect;
    if (rect == nullptr) {
      continue;
    }
    if (usage.hasUniformChannel && !usage.cornerChannels.empty()) {
      auto cornerChannels = usage.cornerChannels;
      std::sort(cornerChannels.begin(), cornerChannels.end());
      const std::string message =
          "Rectangle '" + usage.target +
          "' cannot mix the uniform 'roundness' channel with per-corner channel(s) " +
          JoinChannelNames(cornerChannels) + ".";
      *valid = false;
      AppendValidationError(message, usage.cornerLine > 0 ? usage.cornerLine : usage.uniformLine,
                            errors, diagnostics);
    }
    if (usage.hasUniformChannel) {
      const auto staticCorners = StaticCornerChannels(rect);
      if (!staticCorners.empty()) {
        const std::string message =
            "Rectangle '" + usage.target + "' has static per-corner radius attribute(s) " +
            JoinChannelNames(staticCorners) + " and cannot drive the uniform 'roundness' channel.";
        *valid = false;
        AppendValidationError(message, usage.uniformLine, errors, diagnostics);
      }
    }
  }
}

}  // namespace

bool ValidateNodeChannels(const PAGXDocument& document, std::vector<std::string>* errors,
                          std::vector<PAGXDiagnostic>* diagnostics) {
  std::unordered_map<const Rectangle*, RectangleChannelUsage> usages = {};
  bool valid = true;
  CollectAnimationUsages(document, &usages, &valid, errors, diagnostics);
  CollectDataBindUsages(document, document.dataBinds, &usages);
  for (const auto& node : document.nodes) {
    if (node == nullptr || node->nodeType() != NodeType::Composition) {
      continue;
    }
    const auto* composition = static_cast<const Composition*>(node.get());
    CollectDataBindUsages(document, composition->dataBinds, &usages);
  }
  ValidateUsages(usages, &valid, errors, diagnostics);
  return valid;
}

}  // namespace pagx
