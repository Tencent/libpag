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

#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "pagx/HTMLImporter.h"

namespace pagx {
class PAGXDocument;
}

namespace pagx::cli {

struct ImportResult {
  std::shared_ptr<PAGXDocument> document = nullptr;
  std::string error = {};
  std::vector<std::string> warnings = {};
};

struct ImportFormatOptions {
  std::vector<HTMLImporter::FontReplacement> fontReplacements = {};
  bool svgExpandUse = true;
  bool svgFlattenTransforms = false;
  bool svgPreserveUnknown = false;
  bool inlineResourcesOnly = false;
};

// Acquisition applies only to the current document, never to nested import directives.
enum class HTMLSource { Page, Subset };

/**
 * Parses format-specific options (e.g. --svg-*) from argv. Unrecognized arguments are
 * silently skipped.
 */
void ParseFormatOptions(int argc, char* argv[], ImportFormatOptions* options);

/**
 * Imports a file and converts it to a PAGXDocument. Format is inferred from file extension
 * when `format` is empty. When both target dimensions are set, SVG content is uniformly scaled
 * to fit by default. useViewport uses those dimensions as the SVG viewport.
 */
ImportResult ImportFile(const std::string& filePath, const std::string& format,
                        const ImportFormatOptions& formatOptions, float targetWidth = NAN,
                        float targetHeight = NAN, HTMLSource htmlSource = HTMLSource::Page,
                        bool useViewport = false);

/**
 * Imports from string content and converts it to a PAGXDocument. Format is inferred from
 * the content's root element tag when `format` is empty. Target dimensions follow the same
 * sizing rules as ImportFile().
 */
ImportResult ImportString(const std::string& content, const std::string& format,
                          const ImportFormatOptions& formatOptions, float targetWidth = NAN,
                          float targetHeight = NAN, bool useViewport = false);

/**
 * Imports a file from another format (e.g. SVG) and converts it to PAGX.
 */
int RunImport(int argc, char* argv[]);

}  // namespace pagx::cli
