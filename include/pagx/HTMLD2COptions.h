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
#include <map>
#include <string>
#include <vector>

// The D2C reader accepts both named and legacy numeric text metadata.
#define PAGX_HTML_D2C_NAMED_TEXT_ENUMS 1

namespace pagx {

enum class HTMLD2CFit { Auto, Rem, Vw, Scale, Zoom, None };

struct HTMLD2COptions {
  // Select by exact name or by one-based scene order. Zero selects all matching frames.
  std::string frameName = {};
  size_t frameIndex = 0;
  HTMLD2CFit fit = HTMLD2CFit::Auto;
  bool cullOccluded = true;
  bool keepDecor = false;
  bool svgIcons = false;
  bool templates = false;
  bool names = false;
  float iconMax = 160;
  // Optional directories for hash: assets and relative paths from in-memory documents.
  std::string assetsDirectory = {};
  std::string sourceDirectory = {};
  // An ASCII identifier for independently scoped fragments embedded in the same host page.
  std::string scopeId = {};
  bool googleFonts = false;
  std::string fontCSS = {};
};

struct HTMLD2CFrameReport {
  std::string name = {};
  std::string sourceId = {};
  float width = 0;
  float height = 0;
  HTMLD2CFit fit = HTMLD2CFit::None;
  size_t cssClasses = 0;
  size_t svgSymbols = 0;
  size_t templates = 0;
  size_t placeholders = 0;
  size_t svgFallbacks = 0;
  std::map<std::string, size_t> tags = {};
  std::vector<std::string> diagnostics = {};
};

struct HTMLD2CReport {
  size_t positioningConflicts = 0;
  size_t occluded = 0;
  std::vector<HTMLD2CFrameReport> frames = {};
};

}  // namespace pagx
