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
#include <memory>
#include <string>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/types/Color.h"

namespace pagx {

class PAGXDocument;
class SVGExportBudget;

enum class SVGNativeTrimStatus {
  NotApplicable,
  Ready,
  Failed,
};

struct SVGNativeTrimPlan {
  std::string pathData = {};
  float strokeWidth = 0.0f;
  float measuredLength = 0.0f;
  Color strokeColor = {};
  int64_t durationUs = 0;
  int64_t closeAtUs = 0;
  std::string provenanceDrawId = {};
};

SVGNativeTrimStatus PlanNativeTrimReveal(PAGXDocument* document, const SVGExportOptions& options,
                                         const std::shared_ptr<SVGExportBudget>& budget,
                                         std::vector<std::string>* warnings,
                                         SVGNativeTrimPlan* plan);

}  // namespace pagx
