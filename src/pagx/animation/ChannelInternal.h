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

#include <cstdint>
#include "pagx/nodes/KeyValue.h"
#include "pagx/nodes/Keyframe.h"

namespace pagx {

class Channel;

namespace detail {

KeyValue EvaluateChannelAtFrame(const Channel* channel, Frame frame, float frameRate,
                                bool includeTrailingSpringTail = true);
KeyValue EvaluateChannelAtTime(const Channel* channel, int64_t microseconds, float frameRate,
                               bool includeTrailingSpringTail = true);

}  // namespace detail

}  // namespace pagx
