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

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "pagx/nodes/Keyframe.h"

namespace pagx {

class Channel;
class Node;
class PAGXDocument;
class StateTransition;

struct SpringEasingRawDeclaration {
  std::vector<std::pair<std::string, std::string>> attributes = {};
};

namespace detail {

struct SpringRawMetadataStore;

class SpringRawMetadataAccess {
 public:
  static bool IsSameSpring(const SpringEasing& lhs, const SpringEasing& rhs);
  static void SetKeyframeRaw(PAGXDocument* document, const Channel* channel, Frame time,
                             const SpringEasing& spring,
                             std::shared_ptr<const SpringEasingRawDeclaration> raw);
  static const SpringEasingRawDeclaration* GetKeyframeRaw(const PAGXDocument* document,
                                                          const Channel* channel, Frame time,
                                                          const SpringEasing& spring,
                                                          size_t occurrence = 0);
  static void SetTransitionRaw(PAGXDocument* document, const StateTransition* transition,
                               const SpringEasing& spring,
                               std::shared_ptr<const SpringEasingRawDeclaration> raw);
  static const SpringEasingRawDeclaration* GetTransitionRaw(const PAGXDocument* document,
                                                            const StateTransition* transition,
                                                            const SpringEasing& spring);
  static void AdoptMetadata(PAGXDocument& target, PAGXDocument& source);
  static void ForgetNode(PAGXDocument& document, const Node* node);

 private:
  static SpringRawMetadataStore* EnsureStore(PAGXDocument* document);
};

}  // namespace detail

}  // namespace pagx
