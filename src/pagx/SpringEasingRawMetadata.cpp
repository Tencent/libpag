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

#include "pagx/SpringEasingRawMetadata.h"
#include <cmath>
#include <unordered_map>
#include <utility>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/StateTransition.h"

namespace pagx {

namespace detail {

struct KeyframeRawEntry {
  Frame time = ZeroFrame;
  SpringEasing spring = {};
  std::shared_ptr<const SpringEasingRawDeclaration> raw = nullptr;
};

struct TransitionRawEntry {
  SpringEasing spring = {};
  std::shared_ptr<const SpringEasingRawDeclaration> raw = nullptr;
};

static bool SameSpringValue(float lhs, float rhs) {
  return lhs == rhs || (std::isnan(lhs) && std::isnan(rhs));
}

bool SpringRawMetadataAccess::IsSameSpring(const SpringEasing& lhs, const SpringEasing& rhs) {
  return lhs.model == rhs.model && SameSpringValue(lhs.bounce, rhs.bounce) &&
         SameSpringValue(lhs.stiffness, rhs.stiffness) &&
         SameSpringValue(lhs.damping, rhs.damping) && SameSpringValue(lhs.mass, rhs.mass);
}

struct SpringRawMetadataStore {
  std::unordered_map<const Channel*, std::vector<KeyframeRawEntry>> keyframeRaw = {};
  std::unordered_map<const StateTransition*, TransitionRawEntry> transitionRaw = {};
};

SpringRawMetadataStore* SpringRawMetadataAccess::EnsureStore(PAGXDocument* document) {
  if (document == nullptr) {
    return nullptr;
  }
  if (document->springRawMetadata == nullptr) {
    document->springRawMetadata = std::make_shared<SpringRawMetadataStore>();
  }
  return document->springRawMetadata.get();
}

void SpringRawMetadataAccess::SetKeyframeRaw(
    PAGXDocument* document, const Channel* channel, Frame time, const SpringEasing& spring,
    std::shared_ptr<const SpringEasingRawDeclaration> raw) {
  if (document == nullptr || channel == nullptr) {
    return;
  }
  if (raw == nullptr) {
    if (document->springRawMetadata == nullptr) {
      return;
    }
    auto it = document->springRawMetadata->keyframeRaw.find(channel);
    if (it == document->springRawMetadata->keyframeRaw.end()) {
      return;
    }
    auto& entries = it->second;
    for (auto entryIt = entries.begin(); entryIt != entries.end(); ++entryIt) {
      if (entryIt->time == time && IsSameSpring(entryIt->spring, spring)) {
        entries.erase(entryIt);
        break;
      }
    }
    if (entries.empty()) {
      document->springRawMetadata->keyframeRaw.erase(it);
    }
    return;
  }
  auto* store = EnsureStore(document);
  store->keyframeRaw[channel].push_back({time, spring, std::move(raw)});
}

const SpringEasingRawDeclaration* SpringRawMetadataAccess::GetKeyframeRaw(
    const PAGXDocument* document, const Channel* channel, Frame time, const SpringEasing& spring,
    size_t occurrence) {
  if (document == nullptr || channel == nullptr || document->springRawMetadata == nullptr) {
    return nullptr;
  }
  auto it = document->springRawMetadata->keyframeRaw.find(channel);
  if (it == document->springRawMetadata->keyframeRaw.end()) {
    return nullptr;
  }
  size_t matchIndex = 0;
  for (const auto& entry : it->second) {
    if (entry.time == time && IsSameSpring(entry.spring, spring)) {
      if (matchIndex == occurrence) {
        return entry.raw.get();
      }
      ++matchIndex;
    }
  }
  return nullptr;
}

void SpringRawMetadataAccess::SetTransitionRaw(
    PAGXDocument* document, const StateTransition* transition, const SpringEasing& spring,
    std::shared_ptr<const SpringEasingRawDeclaration> raw) {
  if (document == nullptr || transition == nullptr) {
    return;
  }
  if (raw == nullptr) {
    if (document->springRawMetadata != nullptr) {
      document->springRawMetadata->transitionRaw.erase(transition);
    }
    return;
  }
  auto* store = EnsureStore(document);
  store->transitionRaw[transition] = {spring, std::move(raw)};
}

const SpringEasingRawDeclaration* SpringRawMetadataAccess::GetTransitionRaw(
    const PAGXDocument* document, const StateTransition* transition, const SpringEasing& spring) {
  if (document == nullptr || transition == nullptr || document->springRawMetadata == nullptr) {
    return nullptr;
  }
  auto it = document->springRawMetadata->transitionRaw.find(transition);
  if (it == document->springRawMetadata->transitionRaw.end()) {
    return nullptr;
  }
  return IsSameSpring(it->second.spring, spring) ? it->second.raw.get() : nullptr;
}

void SpringRawMetadataAccess::AdoptMetadata(PAGXDocument& target, PAGXDocument& source) {
  if (source.springRawMetadata == nullptr || &target == &source) {
    return;
  }
  auto* targetStore = EnsureStore(&target);
  for (auto& entry : source.springRawMetadata->keyframeRaw) {
    targetStore->keyframeRaw[entry.first] = std::move(entry.second);
  }
  for (auto& entry : source.springRawMetadata->transitionRaw) {
    targetStore->transitionRaw[entry.first] = std::move(entry.second);
  }
  source.springRawMetadata.reset();
}

void SpringRawMetadataAccess::ForgetNode(PAGXDocument& document, const Node* node) {
  if (node == nullptr || document.springRawMetadata == nullptr) {
    return;
  }
  if (node->nodeType() == NodeType::Channel) {
    document.springRawMetadata->keyframeRaw.erase(static_cast<const Channel*>(node));
  } else if (node->nodeType() == NodeType::StateTransition) {
    document.springRawMetadata->transitionRaw.erase(static_cast<const StateTransition*>(node));
  }
}

}  // namespace detail

}  // namespace pagx
