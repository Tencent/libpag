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

#include "cli/CommandImport.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include "cli/CliUtils.h"
#include "cli/CommandResolve.h"
#include "cli/ImageStorage.h"
#include "cli/ImportOptions.h"
#include "cli/NodeTool.h"
#include "pagx/HTMLImporter.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/SVGImporter.h"
#include "pagx/utils/ImportFormat.h"

namespace pagx::cli {

//--------------------------------------------------------------------------------------------------
// Format-specific option parsing
//--------------------------------------------------------------------------------------------------

void ParseFormatOptions(int argc, char* argv[], ImportFormatOptions* options) {
  for (int i = 0; i < argc; i++) {
    std::string arg = argv[i];
    if (arg == "--svg-no-expand-use") {
      options->svgExpandUse = false;
    } else if (arg == "--svg-flatten-transforms") {
      options->svgFlattenTransforms = true;
    } else if (arg == "--svg-preserve-unknown") {
      options->svgPreserveUnknown = true;
    }
  }
}

//--------------------------------------------------------------------------------------------------
// html-snapshot bridge
//--------------------------------------------------------------------------------------------------

struct SnapshotResult {
  std::string html = {};
  std::string error = {};
};

// Nested resolve needs one document in memory. It uses the same snapshot.js acquisition as
// import.js, without starting another batch, publication, rendering or resolution cycle.
static SnapshotResult RunHTMLSnapshot(const std::string& inputPath) {
  SnapshotResult result;
  auto bin = ResolveHTMLTool("PAGX_HTML_SNAPSHOT_BIN", "launch.js", "snapshot.js");
  if (bin.empty()) {
    result.error =
        "html-snapshot script not found; set PAGX_HTML_SNAPSHOT_BIN or run from a directory "
        "that contains tools/html-snapshot/snapshot.js";
    return result;
  }
  auto exitCode = RunNodeTool(bin, {inputPath, "-o", "-"}, &result.html);
  if (exitCode == 127) {
    result.error =
        "html-snapshot failed: `node` not found on PATH. Install Node.js or set PAGX_NODE_BIN.";
    return result;
  }
  if (exitCode != 0) {
    result.error = "html-snapshot failed (exit code " + std::to_string(exitCode) +
                   "); see stderr above for details";
    return result;
  }
  if (result.html.empty()) {
    result.error = "html-snapshot produced empty output";
    return result;
  }
  return result;
}

//--------------------------------------------------------------------------------------------------
// Import functions
//--------------------------------------------------------------------------------------------------

static SVGImporter::Options ToSVGOptions(const ImportFormatOptions& formatOptions,
                                         float targetWidth, float targetHeight, bool useViewport) {
  SVGImporter::Options svgOptions = {};
  svgOptions.expandUseReferences = formatOptions.svgExpandUse;
  svgOptions.flattenTransforms = formatOptions.svgFlattenTransforms;
  svgOptions.preserveUnknownElements = formatOptions.svgPreserveUnknown;
  svgOptions.useTargetAsViewport = useViewport;
  svgOptions.targetWidth = targetWidth;
  svgOptions.targetHeight = targetHeight;
  return svgOptions;
}

// HTML import behaviour is fixed in code (no longer exposed via CLI/ImportFormatOptions): the
// importer always normalizes the subset, prefers the <body> intrinsic size, recovers flex from
// absolute layout, and downgrades unsupported constructs to warnings rather than hard errors.
// Font replacements are applied before layout.
static HTMLImporter::Options ToHTMLOptions(const ImportFormatOptions& formatOptions,
                                           float targetWidth = NAN, float targetHeight = NAN) {
  HTMLImporter::Options options = {};
  options.targetWidth = targetWidth;
  options.targetHeight = targetHeight;
  options.fontReplacements = formatOptions.fontReplacements;
  if (formatOptions.inlineResourcesOnly)
    options.resourcePolicy = HTMLImporter::ResourcePolicy::InlineOnly;
  return options;
}

static void InlinePathData(PAGXDocument* doc) {
  for (auto& node : doc->nodes) {
    if (node->nodeType() == NodeType::PathData) {
      node->id.clear();
    }
  }
}

ImportResult ImportFile(const std::string& filePath, const std::string& format,
                        const ImportFormatOptions& formatOptions, float targetWidth,
                        float targetHeight, HTMLSource htmlSource, bool useViewport) {
  ImportResult result = {};
  // URL inputs (http/https) are routed through html-snapshot (the snapshot renderer fetches
  // the page) — the SVG/HTML importers can't fetch them on their own. Force the effective
  // format to html for URLs (the extension heuristic would otherwise pick up nonsense like
  // "com" from the hostname).
  bool isUrl = IsHttpUrl(filePath);
  std::string effectiveFormat = ResolveFileImportFormat(filePath, format, &result.error);
  if (!result.error.empty()) return result;
  bool snapshotEnabled = htmlSource == HTMLSource::Page;
  if (isUrl && (!snapshotEnabled || effectiveFormat != "html")) {
    result.error = "URL inputs require HTML browser snapshotting";
    return result;
  }
  if (effectiveFormat == "svg") {
    result.document = SVGImporter::Parse(
        filePath, ToSVGOptions(formatOptions, targetWidth, targetHeight, useViewport));
  } else if (effectiveFormat == "html") {
    auto htmlOptions = ToHTMLOptions(formatOptions, targetWidth, targetHeight);
    if (isUrl) htmlOptions.resourcePolicy = HTMLImporter::ResourcePolicy::InlineOnly;
    if (snapshotEnabled) {
      // Run snapshot.js as a subprocess and feed its stdout (a flat, absolute-positioned
      // subset HTML) straight to the importer. No temp file touches the disk; the HTML
      // lives in this string for the duration of the call.
      auto snap = RunHTMLSnapshot(filePath);
      if (!snap.error.empty()) {
        result.error = snap.error;
        return result;
      }
      result.document = HTMLImporter::ParseString(snap.html, htmlOptions);
    } else {
      // The caller explicitly supplied a prepared subset; no browser is needed.
      result.document = HTMLImporter::Parse(filePath, htmlOptions);
    }
  } else {
    result.error = "unsupported format '" + effectiveFormat + "'";
    return result;
  }
  if (result.document == nullptr) {
    result.error = "failed to parse '" + filePath + "'";
    return result;
  }
  InlinePathData(result.document.get());
  result.warnings = std::move(result.document->errors);
  return result;
}

ImportResult ImportString(const std::string& content, const std::string& format,
                          const ImportFormatOptions& formatOptions, float targetWidth,
                          float targetHeight, bool useViewport) {
  ImportResult result = {};
  std::string effectiveFormat = ResolveImportFormat(format, {}, content);
  if (effectiveFormat == "svg") {
    result.document = SVGImporter::ParseString(
        content, ToSVGOptions(formatOptions, targetWidth, targetHeight, useViewport));
  } else if (effectiveFormat == "html") {
    result.document =
        HTMLImporter::ParseString(content, ToHTMLOptions(formatOptions, targetWidth, targetHeight));
  } else {
    result.error = "unsupported inline import format '" + effectiveFormat + "'";
    return result;
  }
  if (result.document == nullptr) {
    result.error = "failed to parse inline content";
    return result;
  }
  InlinePathData(result.document.get());
  result.warnings = std::move(result.document->errors);
  return result;
}

//--------------------------------------------------------------------------------------------------
// CLI entry point
//--------------------------------------------------------------------------------------------------

int RunImport(int argc, char* argv[]) {
  ImportOptions options = {};
  auto parseResult = ParseImportOptions(argc, argv, &options);
  if (parseResult != 0) {
    return parseResult == -1 ? 0 : parseResult;
  }

  if ((options.format == "html" && !options.html.noSnapshot) || options.render) {
    auto script = ResolveHTMLTool("PAGX_IMPORT_BIN", "launch-import.js", "import.js");
    if (script.empty()) {
      std::cerr << "pagx import: runtime not found; install the complete @libpag/pagx package "
                   "or set PAGX_IMPORT_BIN\n";
      return 1;
    }
    auto executable = CurrentExecutablePath();
    if (executable.empty()) {
      std::cerr << "pagx import: cannot locate the invoking native binary\n";
      return 1;
    }
    return RunNodeTool(script, {"--request", ImportRequest(options, executable)});
  }

  auto result = ImportFile(options.inputFile, options.format, options.formatOptions, NAN, NAN,
                           options.html.noSnapshot ? HTMLSource::Subset : HTMLSource::Page);
  if (!result.error.empty()) {
    std::cerr << "pagx import: error: " << result.error << "\n";
    return 1;
  }
  if (options.verbose) {
    for (auto& warning : result.warnings) {
      std::cerr << "pagx import: warning: " << warning << "\n";
    }
  }

  if (options.resolve) {
    // The HTML importer records external SVG `<img>` sources as already-resolved paths and
    // inline `<svg>` as directive content, so no base directory prefix is needed here.
    auto resolveStats = ResolveDocument(result.document.get(), "", options.formatOptions);
    if (resolveStats.errorCount > 0) {
      // A directive that cannot be resolved must not abort the whole conversion. This happens for
      // an external SVG `<img>` whose source the snapshot pass could not inline into a
      // `data:`/local reference — e.g. a site-absolute `/icon.svg` path from a URL import, a 404 /
      // cross-origin fetch, or an image that mounted only after the inline pass (common on
      // JS-rendered pages, where the animation-capture virtual clock defers DOM mounts). Such a
      // source ends up as a bare `import` directive that resolve then tries to read as a local
      // file and fails. Treat this like the non-fatal handling of an unresolvable raster `<img>`
      // (preserved as an empty image slot): one missing external asset must not discard an
      // otherwise-complete document. Drop the leftover directive so the Layer becomes a plain
      // (empty) box and the output stays fully flattened — `pagx render` rejects any document that
      // still carries an unresolved directive.
      int dropped = DropUnresolvedDirectives(result.document.get());
      std::cerr << "pagx import: warning: failed to resolve " << resolveStats.errorCount
                << " import directive(s); dropped " << dropped
                << " unresolvable reference(s) from the output\n";
    }
  }

  auto optimizeResult = PAGXOptimizer::Optimize(result.document.get());
  if (options.verbose && !optimizeResult.converged) {
    std::cerr << "pagx import: warning: PAGXOptimizer did not converge within "
              << optimizeResult.iterationsUsed << " iteration(s); output may be sub-optimal\n";
  }

  auto outputParent = std::filesystem::u8path(options.outputFile).parent_path();
  std::error_code ec;
  if (!outputParent.empty()) std::filesystem::create_directories(outputParent, ec);
  if (ec) {
    std::cerr << "pagx import: error: cannot create output directory: " << ec.message() << "\n";
    return 1;
  }

  // Normalise image resources to the requested storage mode. Relative image paths recorded by the
  // importer are anchored at the input document's directory, so that is the default base; copied
  // files land next to the output PAGX. URL inputs have no local base, so image relocation is
  // skipped for them.
  {
    ImageStorageOptions imageOptions = {};
    imageOptions.mode = options.imageStorage;
    std::string inputDir =
        IsHttpUrl(options.inputFile) ? std::string() : GetDirectory(options.inputFile);
    imageOptions.baseDir = !options.imageBaseDir.empty() ? options.imageBaseDir : inputDir;
    // The importer anchors relative `<img>` paths at the input file's directory, so that is the
    // prefix to strip back off when recovering the authored `source`.
    imageOptions.documentDir = inputDir;
    imageOptions.outputDir = GetDirectory(options.outputFile);
    imageOptions.deferCopy = options.deferImageStorage;
    ApplyImageStorage(result.document.get(), imageOptions, "pagx import");
  }

  auto xml = PAGXExporter::ToXML(*result.document);
  if (!WriteStringToFile(xml, options.outputFile, "pagx import")) {
    return 1;
  }

  return 0;
}

}  // namespace pagx::cli
