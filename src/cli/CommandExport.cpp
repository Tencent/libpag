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

#include "cli/CommandExport.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "cli/CliUtils.h"
#include "pagx/HTMLExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PPTExporter.h"
#include "pagx/SVGExporter.h"

namespace pagx::cli {

struct ExportOptions {
  std::vector<std::string> inputFiles = {};
  std::string outputFile = {};
  std::string format = {};
  int svgIndent = 2;
  bool svgNoXmlDeclaration = false;
  std::optional<pagx::SVGStaticExportPolicy> svgStaticPolicy = std::nullopt;
  std::optional<pagx::SVGTextExportMode> svgTextMode = std::nullopt;
  bool svgNoAnimation = false;
  pagx::SVGAnimationSelection svgAnimationSelection = pagx::SVGAnimationSelection::Default;
  pagx::SVGAnimationPolicy svgAnimationPolicy = pagx::SVGAnimationPolicy::Strict;
  std::string svgAnimationId = {};
  bool svgAnimationSelected = false;
  std::vector<std::string> fontFiles = {};
  bool textToPath = false;
  bool pptBakeUnsupported = true;
  bool pptIgnoreGlyphRuns = false;
};

static void PrintUsage() {
  std::cout
      << "Usage: pagx export [options]\n"
      << "\n"
      << "Export a PAGX file to another format.\n"
      << "\n"
      << "Options:\n"
      << "  --input <file>              Input PAGX file (required; repeat to add more slides,\n"
      << "                              pptx only). Each --input becomes one slide in the deck.\n"
      << "  --output <file>             Output file (default: <first input>.<format>)\n"
      << "  --format <format>           Output format (svg, pptx, html; inferred from --output "
         "extension)\n"
      << "  --text-to-path              Convert text to path geometry (pptx only; SVG uses\n"
      << "                              --svg-text-mode)\n"
      << "\n"
      << "SVG options:\n"
      << "  --svg-indent <n>            Indentation spaces (default: 2, valid range: 0-16)\n"
      << "  --svg-no-xml-declaration    Omit the <?xml ...?> declaration\n"
      << "  --svg-static-policy <p>     vector-only | preserve-appearance | best-effort\n"
      << "  --svg-text-mode <m>         native | fidelity\n"
      << "  --svg-no-animation          Do not export SMIL animations\n"
      << "  --svg-animation <id>        Export only the named Animation\n"
      << "  --svg-all-animations        Export every top-level Animation\n"
      << "  --svg-animation-policy <p>  strict | best-effort (default: strict)\n"
      << "  --font <path>               Register a font file for SVG output (repeatable)\n"
      << "\n"
      << "PPT options:\n"
      << "  --ppt-no-bake-unsupported\n"
      << "                              Do not bake layers that use features OOXML cannot\n"
      << "                              represent natively (masks, scrollRect clipping, blend\n"
      << "                              modes outside of Normal/Multiply/Screen/Darken/Lighten,\n"
      << "                              wide-gamut color, and BackgroundBlurStyle) into PNG\n"
      << "                              patches. By default these layers are baked so the slide\n"
      << "                              matches the tgfx renderer; for unsupported blend modes\n"
      << "                              and BackgroundBlurStyle the backdrop beneath the layer\n"
      << "                              is baked too so the composite (or frosted-glass blur)\n"
      << "                              renders correctly, at the cost of turning native content\n"
      << "                              under the patch into pixels. Pass this flag to silently\n"
      << "                              drop those features and emit the layer as editable\n"
      << "                              shapes instead (mask ignored, scrollRect dropped, blend\n"
      << "                              falls back to Normal, wide-gamut clamped to sRGB).\n"
      << "  --ppt-ignore-glyphruns\n"
      << "                              Ignore the GlyphRun geometry carried by Text nodes and\n"
      << "                              emit native, editable PowerPoint text derived from the\n"
      << "                              Text's text attribute instead. By default a Text with\n"
      << "                              GlyphRun data is rendered as custom glyph paths for exact\n"
      << "                              fidelity; pass this flag to trade that fidelity for\n"
      << "                              editable text. Text nodes without GlyphRun data are\n"
      << "                              unaffected. Opposite of --text-to-path; if both are\n"
      << "                              given, --text-to-path wins.\n"
      << "\n"
      << "Examples:\n"
      << "  pagx export --input icon.pagx                    # PAGX to icon.svg\n"
      << "  pagx export --input icon.pagx --output out.svg   # PAGX to out.svg\n"
      << "  pagx export --input icon.pagx --output out.pptx  # PAGX to out.pptx\n"
      << "  pagx export --format svg --input icon.pagx       # force SVG output format\n"
      << "  pagx export --format pptx --input icon.pagx      # force PPTX output format\n"
      << "  pagx export --input a.pagx --input b.pagx --output deck.pptx\n"
      << "                                                   # multi-slide deck (one slide per "
         "input)\n"
      << "  pagx export --input icon.pagx --svg-indent 4     # 4-space indent\n"
      << "  pagx export --input icon.pagx --output out.pptx --text-to-path\n"
      << "                                                   # PPT: convert text to paths\n"
      << "  pagx export --input icon.pagx --output out.pptx --ppt-no-bake-unsupported\n"
      << "                                                   # keep unsupported features "
         "editable\n"
      << "  pagx export --input icon.pagx --output out.pptx --ppt-ignore-glyphruns\n"
      << "                                                   # emit editable text, ignore "
         "GlyphRuns\n"
      << "  pagx export --input icon.pagx --output icon.html # PAGX to HTML\n";
}

static int ParseOptions(int argc, char* argv[], ExportOptions* options) {
  int i = 1;
  while (i < argc) {
    std::string arg = argv[i];
    if (arg == "--input" && i + 1 < argc) {
      options->inputFiles.emplace_back(argv[++i]);
    } else if (arg == "--output" && i + 1 < argc) {
      options->outputFile = argv[++i];
    } else if (arg == "--format" && i + 1 < argc) {
      options->format = argv[++i];
    } else if (arg == "--svg-indent" && i + 1 < argc) {
      char* endPtr = nullptr;
      long value = strtol(argv[++i], &endPtr, 10);
      if (endPtr == argv[i] || *endPtr != '\0' || value < 0 || value > 16) {
        std::cerr << "pagx export: error: invalid indent '" << argv[i] << "' (must be 0-16)\n";
        return 1;
      }
      options->svgIndent = static_cast<int>(value);
    } else if (arg == "--svg-no-xml-declaration") {
      options->svgNoXmlDeclaration = true;
    } else if (arg == "--svg-static-policy" && i + 1 < argc) {
      std::string value = argv[++i];
      if (value == "vector-only") {
        options->svgStaticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
      } else if (value == "preserve-appearance") {
        options->svgStaticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
      } else if (value == "best-effort") {
        options->svgStaticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
      } else {
        std::cerr << "pagx export: error: invalid --svg-static-policy '" << value << "'\n";
        return 1;
      }
    } else if (arg == "--svg-text-mode" && i + 1 < argc) {
      std::string value = argv[++i];
      if (value == "native") {
        options->svgTextMode = pagx::SVGTextExportMode::Native;
      } else if (value == "fidelity") {
        options->svgTextMode = pagx::SVGTextExportMode::Fidelity;
      } else {
        std::cerr << "pagx export: error: invalid --svg-text-mode '" << value << "'\n";
        return 1;
      }
    } else if (arg == "--svg-no-animation") {
      options->svgNoAnimation = true;
    } else if (arg == "--svg-animation" && i + 1 < argc) {
      if (options->svgAnimationSelected) {
        std::cerr << "pagx export: error: --svg-animation and --svg-all-animations are "
                     "mutually exclusive\n";
        return 1;
      }
      options->svgAnimationSelection = pagx::SVGAnimationSelection::Named;
      options->svgAnimationId = argv[++i];
      options->svgAnimationSelected = true;
    } else if (arg == "--svg-animation-policy" && i + 1 < argc) {
      std::string value = argv[++i];
      if (value == "strict") {
        options->svgAnimationPolicy = pagx::SVGAnimationPolicy::Strict;
      } else if (value == "best-effort") {
        options->svgAnimationPolicy = pagx::SVGAnimationPolicy::BestEffort;
      } else {
        std::cerr << "pagx export: error: invalid --svg-animation-policy '" << value << "'\n";
        return 1;
      }
    } else if (arg == "--svg-all-animations") {
      if (options->svgAnimationSelected) {
        std::cerr << "pagx export: error: --svg-animation and --svg-all-animations are "
                     "mutually exclusive\n";
        return 1;
      }
      options->svgAnimationSelection = pagx::SVGAnimationSelection::All;
      options->svgAnimationSelected = true;
    } else if (arg == "--font" && i + 1 < argc) {
      options->fontFiles.emplace_back(argv[++i]);
    } else if (arg == "--text-to-path") {
      options->textToPath = true;
    } else if (arg == "--ppt-no-bake-unsupported") {
      options->pptBakeUnsupported = false;
    } else if (arg == "--ppt-ignore-glyphruns") {
      options->pptIgnoreGlyphRuns = true;
    } else if (arg == "--help" || arg == "-h") {
      PrintUsage();
      return -1;
    } else if (arg[0] == '-') {
      std::cerr << "pagx export: error: unknown option '" << arg << "'\n";
      return 1;
    } else {
      std::cerr << "pagx export: error: unexpected argument '" << arg
                << "', use --input to specify the input file\n";
      return 1;
    }
    i++;
  }

  if (options->svgNoAnimation && options->svgAnimationSelected) {
    std::cerr << "pagx export: error: --svg-no-animation conflicts with the animation selection\n";
    return 1;
  }

  if (options->inputFiles.empty()) {
    std::cerr << "pagx export: error: missing --input file\n";
    return 1;
  }

  if (options->format.empty() && !options->outputFile.empty()) {
    options->format = GetFileExtension(options->outputFile);
  }
  if (options->format.empty()) {
    std::cerr << "pagx export: error: cannot infer output format, use --format or specify an "
                 "output file with a known extension\n";
    return 1;
  }

  if (options->format != "pptx" && options->inputFiles.size() > 1) {
    std::cerr << "pagx export: error: multiple --input files are only supported for pptx output\n";
    return 1;
  }

  if (options->format != "svg" && !options->fontFiles.empty()) {
    std::cerr << "pagx export: error: --font requires SVG output\n";
    return 1;
  }

  if (options->textToPath && options->format == "svg") {
    std::cerr << "pagx export: error: --text-to-path is not applicable to SVG output; use "
                 "--svg-text-mode instead\n";
    return 1;
  }

  if (options->outputFile.empty()) {
    options->outputFile = ReplaceExtension(options->inputFiles.front(), options->format);
  }

  return 0;
}

static int ExportToSVG(const ExportOptions& options) {
  auto document = LoadDocument(options.inputFiles.front(), "pagx export");
  if (document == nullptr) {
    return 1;
  }
  if (document->hasUnresolvedImports()) {
    std::cerr << "pagx export: error: unresolved import directive, run 'pagx resolve' first\n";
    return 1;
  }

  FontConfig fontConfig = document->fontConfig();
  if (!LoadFontConfig(&fontConfig, options.fontFiles, {}, "pagx export")) {
    return 1;
  }

  SVGExporter::Options svgOptions = {};
  svgOptions.fontConfig = &fontConfig;
  svgOptions.indent = options.svgIndent;
  svgOptions.xmlDeclaration = !options.svgNoXmlDeclaration;
  svgOptions.staticPolicy =
      options.svgStaticPolicy.value_or(pagx::SVGStaticExportPolicy::PreserveAppearance);
  svgOptions.textMode = options.svgTextMode.value_or(pagx::SVGTextExportMode::Fidelity);
  svgOptions.exportAnimation = !options.svgNoAnimation;
  svgOptions.animation.selection = options.svgAnimationSelection;
  svgOptions.animation.animationId = options.svgAnimationId;
  svgOptions.animation.policy = options.svgAnimationPolicy;

  std::vector<std::string> warnings;
  if (!SVGExporter::ToFile(*document, options.outputFile, svgOptions, &warnings)) {
    for (const auto& warning : warnings) {
      std::cerr << "pagx export: warning: " << warning << "\n";
    }
    std::cerr << "pagx export: error: failed to write '" << options.outputFile
              << "' (see warnings above)\n";
    return 1;
  }
  for (const auto& warning : warnings) {
    std::cerr << "pagx export: warning: " << warning << "\n";
  }

  std::cout << "pagx export: wrote " << options.outputFile << "\n";
  return 0;
}

static int ExportToHTML(const ExportOptions& options) {
  const auto& inputFile = options.inputFiles.front();
  auto document = PAGXImporter::FromFile(inputFile);
  if (document == nullptr) {
    std::cerr << "pagx export: error: failed to load '" << inputFile << "'\n";
    return 1;
  }
  for (auto& error : document->errors) {
    std::cerr << "pagx export: warning: " << error << "\n";
  }
  if (document->hasUnresolvedImports()) {
    std::cerr << "pagx export: error: unresolved import directive, run 'pagx resolve' first\n";
    return 1;
  }

  std::string errorMsg;
  if (!HTMLExporter::ToFile(*document, options.outputFile, {}, &errorMsg)) {
    std::cerr << "pagx export: error: " << (errorMsg.empty() ? "export failed" : errorMsg) << "\n";
    return 1;
  }

  std::cout << "pagx export: wrote " << options.outputFile << "\n";
  return 0;
}

static int ExportToPPT(const ExportOptions& options) {
  std::vector<std::shared_ptr<PAGXDocument>> documents = {};
  documents.reserve(options.inputFiles.size());
  for (const auto& inputFile : options.inputFiles) {
    auto document = PAGXImporter::FromFile(inputFile);
    if (document == nullptr) {
      std::cerr << "pagx export: error: failed to load '" << inputFile << "'\n";
      return 1;
    }
    for (auto& error : document->errors) {
      std::cerr << "pagx export: warning: " << error << "\n";
    }
    if (document->hasUnresolvedImports()) {
      std::cerr << "pagx export: error: unresolved import directive in '" << inputFile
                << "', run 'pagx resolve' first\n";
      return 1;
    }
    documents.emplace_back(std::move(document));
  }

  std::vector<PAGXDocument*> documentPtrs = {};
  documentPtrs.reserve(documents.size());
  for (const auto& document : documents) {
    documentPtrs.emplace_back(document.get());
  }

  PPTExporter::Options pptOptions = {};
  pptOptions.convertTextToPath = options.textToPath;
  pptOptions.bakeUnsupported = options.pptBakeUnsupported;
  pptOptions.ignoreGlyphRuns = options.pptIgnoreGlyphRuns;

  if (!PPTExporter::ToFile(documentPtrs, options.outputFile, pptOptions)) {
    std::cerr << "pagx export: error: failed to write '" << options.outputFile << "'\n";
    return 1;
  }

  std::cout << "pagx export: wrote " << options.outputFile << "\n";
  return 0;
}

int RunExport(int argc, char* argv[]) {
  ExportOptions options = {};
  auto parseResult = ParseOptions(argc, argv, &options);
  if (parseResult != 0) {
    return parseResult == -1 ? 0 : parseResult;
  }

  if (options.format == "svg") {
    return ExportToSVG(options);
  }
  if (options.format == "pptx") {
    return ExportToPPT(options);
  }

  if (options.format == "html") {
    return ExportToHTML(options);
  }

  std::cerr << "pagx export: error: unsupported format '" << options.format << "'\n";
  return 1;
}

}  // namespace pagx::cli
