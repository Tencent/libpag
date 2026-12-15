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

#include "cli/CommandImport.h"
#include "cli/ImageStorage.h"

namespace pagx::cli {

struct HTMLImportOptions {
  bool noSnapshot = false;
  bool keepSubset = false;
  bool inlineIconFonts = true;
  bool captureAnimations = false;
  bool scrollReveal = false;
  bool downloadFonts = false;
  bool embedFonts = false;
  bool downloadImages = false;
  std::string scenario;
  std::string checkpoint;
  std::string browserEngine;
  std::string fontDir;
  std::string imageDir;
  std::string selector;
  std::string batchDir;
  std::string archiveRoot;
  std::vector<std::string> allowOrigins;
  std::vector<std::string> cookies;
  std::vector<std::string> headers;
  double viewportWidth = -1;
  double viewportHeight = -1;
  double waitMs = -1;
};

struct ImportOptions {
  std::string inputFile;
  std::string outputFile;
  std::string outputDir;
  std::string outputName;
  std::string format;
  ImportFormatOptions formatOptions;
  HTMLImportOptions html;
  bool verbose = false;
  bool resolve = true;
  bool render = false;
  bool preview = false;
  bool dryRun = false;
  bool skipExisting = false;
  double renderScale = 1;
  double previewColumns = -1;
  ImageStorageMode imageStorage = ImageStorageMode::External;
  std::string imageBaseDir;
  bool deferImageStorage = false;
};

bool IsHttpUrl(const std::string& path);
std::string ResolveFileImportFormat(const std::string& path, const std::string& format,
                                    std::string* error);
/** Parses and validates import flags before any browser or publication work begins. */
int ParseImportOptions(int argc, char* argv[], ImportOptions* options);
/** Serializes the versioned, normalized request consumed by import.js. */
std::string ImportRequest(const ImportOptions& options, const std::string& executable);

}  // namespace pagx::cli
