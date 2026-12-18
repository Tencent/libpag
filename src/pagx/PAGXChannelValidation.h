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

#pragma once

#include <string>
#include <vector>

namespace pagx {

class PAGXDocument;
struct PAGXDiagnostic;

/**
 * Validates Rectangle corner channel combinations that the runtime cannot apply consistently:
 * the uniform `roundness` channel cannot be mixed with per-corner radius channels across
 * animations or DataBind targets, and a Rectangle with static per-corner radius attributes cannot
 * drive the uniform `roundness` channel. Non-float corner animation channels are also rejected.
 * Appends one diagnostic per conflict (deduplicated) to the supplied error and diagnostic lists.
 * Returns false when any conflict exists.
 */
bool ValidateNodeChannels(const PAGXDocument& document, std::vector<std::string>* errors,
                          std::vector<PAGXDiagnostic>* diagnostics);

}  // namespace pagx
