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

#include "cli/ImportOptions.h"
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include "cli/CliUtils.h"
#include "pagx/html/importer/HTMLStyleCascade.h"
#include "pagx/utils/ImportFormat.h"

namespace pagx::cli {

// Returns true when `path[0..n)` matches `prefix[0..n)` after ASCII lower-casing. Caller
// passes the prefix length explicitly so we don't pay for `strlen` on a literal each call.
static bool StartsWithLower(const std::string& path, const char* prefix, size_t n) {
  if (path.size() < n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (std::tolower(static_cast<unsigned char>(path[i])) != prefix[i]) {
      return false;
    }
  }
  return true;
}

// Returns true when `path` begins with `http://` or `https://` (case-insensitive). The
// html-snapshot script accepts URLs natively, so we bypass the on-disk file checks for
// these inputs.
bool IsHttpUrl(const std::string& path) {
  if (path.size() < 7) {
    return false;
  }
  return StartsWithLower(path, "http://", 7) || StartsWithLower(path, "https://", 8);
}

std::string ResolveFileImportFormat(const std::string& filePath, const std::string& format,
                                    std::string* error) {
  if (IsHttpUrl(filePath)) {
    return format.empty() ? "html" : ResolveImportFormat(format, {}, {});
  }
  auto inferred = ResolveImportFormat(format, filePath, {});
  if (!inferred.empty()) return inferred;
  std::ifstream input(std::filesystem::u8path(filePath), std::ios::binary);
  if (!input) {
    *error = "Failed to read import source: " + filePath;
    return {};
  }
  std::ostringstream content;
  content << input.rdbuf();
  if (input.bad()) {
    *error = "Failed to read import source: " + filePath;
    return {};
  }
  return ResolveImportFormat({}, filePath, content.str());
}

static void PrintUsage() {
  std::cout << R"(Usage: pagx import [input] [options]

Import SVG, HTML or a ZIP website into PAGX. HTML pages and URLs are rendered in a browser;
interaction scenarios export independent static checkpoints in one session.

Input and output:
  --input <file|url>              Alternative to a single positional input
  -o, --output <file>             One PAGX file (default: beside local input)
  --output-dir <dir>              Artifact directory; required for multiple results
  --output-name <name>            Base name with --output-dir; required for URLs
  --format <svg|html>             Force input format (otherwise inferred)
  --images <external|embed>       Image storage (default: external)
  --image-base-dir <dir>          Base directory for relative image resources
  --no-resolve                    Keep import directives; incompatible with rendering
  --verbose, -v                   Print conversion warnings

Artifacts (SVG and HTML):
  --render                        Render each imported PAGX to PNG
  --render-scale <number>         Positive PNG scale (default: 1; requires rendering)
  --preview                       Render PNGs and assemble contact sheets
  --preview-columns <1..32>       Columns in contact sheets; requires --preview

HTML options:
  --html-scenario <file.json>     Replay and export all named capture steps
  --html-checkpoint <name>        Export only this state, replaying preceding actions
  --html-browser-engine <name>    puppeteer or playwright (env: HTML_SNAPSHOT_BROWSER)
  --html-no-snapshot              Convert a prepared local subset without a browser
  --html-keep-subset              Keep intermediate <name>.subset.html files
  --html-capture-animations       Capture page animations (default: static frame)
  --html-viewport-width <px>      Browser viewport width (positive integer)
  --html-viewport-height <px>     Browser viewport height (positive integer)
  --html-wait-ms <ms>             Additional readiness delay (nonnegative integer)
  --html-selector <css>           Wait for a selector before capture
  --html-scroll-reveal            Scroll to reveal lazy content before capture
  --html-no-inline-icon-fonts     Disable icon-font glyph conversion to SVG
  --html-download-fonts           Download web fonts for native font fallbacks
  --html-embed-fonts              Embed fonts; implies --html-download-fonts
  --html-font-dir <dir>           Downloaded font directory
  --font-replacement <families> <weight> <style> <target-family> <target-face>
                                 Replace one source font request before layout
                                 Use --font-replacement=<families> for leading-dash families
  --html-download-images          Download page images instead of snapshot inlining
  --html-image-dir <dir>          Downloaded image directory
  --html-cookie <name=value>      URL cookie (repeatable)
  --html-header <Key: Value>      URL request header (repeatable)
  --html-batch <dir>              Recursively import HTML files; requires --output-dir
  --html-root <path>              ZIP website root inside the archive (default: archive root)
  --html-allow-origin <origin>    Allow a remote HTTP(S) origin for ZIP resources (repeatable)
  --skip-existing                 Batch: skip complete sets of requested artifacts
  --dry-run                       Batch: list work without creating outputs or a browser

SVG options (also apply to nested SVG imports):
  --svg-no-expand-use             Do not expand <use> references
  --svg-flatten-transforms        Flatten nested transforms
  --svg-preserve-unknown          Preserve unsupported SVG elements

Examples:
  pagx import icon.svg -o icon.pagx --preview
  pagx import page.html --html-scenario states.json --output-dir out --preview
  pagx import page.html --html-scenario states.json --html-checkpoint ready -o ready.pagx
  pagx import https://example.com --output-dir out --output-name demo
  pagx import --html-batch pages --output-dir out --preview
  pagx import website.zip --output-dir out --preview
)";
}

static int ImportArgumentError(const std::string& message) {
  std::cerr << "pagx import: error: " << message << "\n";
  return 2;
}

static int ValidateInput(ImportOptions& o, bool zipInput) {
  auto& h = o.html;
  if (o.inputFile.empty() && h.batchDir.empty()) return ImportArgumentError("missing input");
  if (!zipInput && (!h.archiveRoot.empty() || !h.allowOrigins.empty()))
    return ImportArgumentError("--html-root and --html-allow-origin require ZIP input");
  if (zipInput && (h.noSnapshot || !h.scenario.empty() || !h.batchDir.empty()))
    return ImportArgumentError(
        "ZIP requires HTML snapshotting and cannot combine with batch or scenario");
  if (zipInput && (!o.outputName.empty() || (o.outputDir.empty() && o.outputFile.empty())))
    return ImportArgumentError(
        "ZIP input requires --output-dir or --output; names derive from page paths");
  if (!h.batchDir.empty() &&
      (!o.inputFile.empty() || !o.outputFile.empty() || !o.outputName.empty())) {
    return ImportArgumentError(
        "--html-batch cannot be combined with an input, --output or --output-name");
  }
  if ((!o.outputFile.empty() && !o.outputDir.empty()) ||
      (!o.outputName.empty() && o.outputDir.empty())) {
    return ImportArgumentError("use --output or --output-dir [--output-name], exclusively");
  }
  if (!h.batchDir.empty() && o.outputDir.empty())
    return ImportArgumentError("--html-batch requires --output-dir");
  if (h.batchDir.empty() && !zipInput && (o.dryRun || o.skipExisting))
    return ImportArgumentError("--dry-run and --skip-existing require --html-batch or ZIP input");
  if (o.format.empty() && (zipInput || !h.batchDir.empty())) o.format = "html";
  std::string formatError;
  o.format = ResolveFileImportFormat(o.inputFile, o.format, &formatError);
  if (!formatError.empty()) return ImportArgumentError(formatError);
  return 0;
}

static int ValidateCapture(ImportOptions& o, bool zipInput, bool htmlOptions,
                           bool snapshotOptions) {
  auto& h = o.html;
  HTMLStyleCascade::FontMap replacements;
  std::string replacementError;
  if (!HTMLStyleCascade::BuildFontMap(o.formatOptions.fontReplacements, replacements,
                                      &replacementError))
    return ImportArgumentError("--font-replacement: " + replacementError);
  if (!o.formatOptions.fontReplacements.empty() && o.format != "html")
    return ImportArgumentError("--font-replacement requires HTML input");
  if (o.format != "html" && o.format != "svg")
    return ImportArgumentError("unsupported format '" + o.format + "'");
  if (zipInput && o.format != "html") return ImportArgumentError("ZIP input requires HTML format");
  if (htmlOptions && o.format != "html")
    return ImportArgumentError("--html-* options require HTML input");
  if (IsHttpUrl(o.inputFile) && (o.format != "html" || h.noSnapshot))
    return ImportArgumentError("URL inputs require HTML browser snapshotting");
  if (o.formatOptions.inlineResourcesOnly && (o.format != "html" || !h.noSnapshot))
    return ImportArgumentError("--inline-resources-only requires a prepared HTML subset");
  if (h.noSnapshot && snapshotOptions)
    return ImportArgumentError("--html-no-snapshot cannot be combined with HTML capture options");
  if (!h.checkpoint.empty() && h.scenario.empty())
    return ImportArgumentError("--html-checkpoint requires --html-scenario");
  if (!h.scenario.empty() &&
      (!h.batchDir.empty() || h.captureAnimations || h.scrollReveal || h.viewportWidth >= 0 ||
       h.viewportHeight >= 0 || h.waitMs >= 0 || !h.selector.empty())) {
    return ImportArgumentError(
        "--html-scenario owns viewport and readiness; cannot combine with batch, animation, "
        "viewport, wait, selector or scroll-reveal options");
  }
  if (!h.browserEngine.empty() && h.browserEngine != "puppeteer" && h.browserEngine != "playwright")
    return ImportArgumentError("unsupported --html-browser-engine");
  if ((!h.cookies.empty() || !h.headers.empty()) && !IsHttpUrl(o.inputFile))
    return ImportArgumentError("HTML cookies/headers require a URL input");
  h.downloadFonts |= h.embedFonts;
  if (!h.fontDir.empty() && !h.downloadFonts)
    return ImportArgumentError(
        "--html-font-dir requires --html-download-fonts or --html-embed-fonts");
  if (!h.imageDir.empty() && !h.downloadImages)
    return ImportArgumentError("--html-image-dir requires --html-download-images");
  return 0;
}

static int ValidateOutput(ImportOptions& o, bool zipInput, bool scaleSpecified) {
  auto& h = o.html;
  o.render |= o.preview;
  if (o.deferImageStorage && (o.render || (o.format == "html" && !h.noSnapshot))) {
    return ImportArgumentError("--defer-image-storage is only valid during native conversion");
  }
  if (o.render && !o.resolve)
    return ImportArgumentError("rendering and --preview cannot be combined with --no-resolve");
  if (o.previewColumns >= 0 && !o.preview)
    return ImportArgumentError("--preview-columns requires --preview");
  if (scaleSpecified && !o.render)
    return ImportArgumentError("--render-scale requires --render or --preview");
  if (!o.outputName.empty() && (o.outputName == "." || o.outputName == ".." ||
                                o.outputName.find_first_of("/\\") != std::string::npos))
    return ImportArgumentError("--output-name must be a filename, not a path");
  if (IsHttpUrl(o.inputFile) && o.outputFile.empty() &&
      (o.outputDir.empty() || o.outputName.empty()))
    return ImportArgumentError("URL input requires --output or --output-dir with --output-name");
  // Scenarios determine cardinality and checkpoint names in the HTML runtime before any side effects.
  if (!zipInput && h.scenario.empty() && h.batchDir.empty() && o.outputFile.empty()) {
    if (o.outputDir.empty()) o.outputFile = ReplaceExtension(o.inputFile, "pagx");
    else {
      if (o.outputName.empty())
        o.outputName = std::filesystem::u8path(o.inputFile).stem().u8string();
      o.outputFile =
          (std::filesystem::u8path(o.outputDir) / std::filesystem::u8path(o.outputName + ".pagx"))
              .u8string();
    }
  }
  std::error_code ec;
  if (!o.outputFile.empty() &&
      std::filesystem::is_directory(std::filesystem::u8path(o.outputFile), ec))
    return ImportArgumentError("--output must name a file, not a directory");
  if (!o.outputFile.empty() && !IsHttpUrl(o.inputFile)) {
    const auto input = std::filesystem::u8path(o.inputFile);
    const auto output = std::filesystem::u8path(o.outputFile);
    if (std::filesystem::absolute(input).lexically_normal() ==
            std::filesystem::absolute(output).lexically_normal() ||
        std::filesystem::equivalent(input, output, ec)) {
      return ImportArgumentError("output must differ from input");
    }
  }
  return 0;
}

int ParseImportOptions(int argc, char* argv[], ImportOptions* options) {
  auto& o = *options;
  auto& h = o.html;
  std::map<std::string, std::string*> strings = {{"--input", &o.inputFile},
                                                 {"--output", &o.outputFile},
                                                 {"-o", &o.outputFile},
                                                 {"--output-dir", &o.outputDir},
                                                 {"--output-name", &o.outputName},
                                                 {"--format", &o.format},
                                                 {"--image-base-dir", &o.imageBaseDir},
                                                 {"--html-scenario", &h.scenario},
                                                 {"--html-checkpoint", &h.checkpoint},
                                                 {"--html-browser-engine", &h.browserEngine},
                                                 {"--html-font-dir", &h.fontDir},
                                                 {"--html-image-dir", &h.imageDir},
                                                 {"--html-selector", &h.selector},
                                                 {"--html-batch", &h.batchDir},
                                                 {"--html-root", &h.archiveRoot}};
  std::map<std::string, bool*> switches = {
      {"--verbose", &o.verbose},
      // Internal handoff: the JS runtime owns publication of external resources.
      {"--defer-image-storage", &o.deferImageStorage},
      {"--inline-resources-only", &o.formatOptions.inlineResourcesOnly},
      {"-v", &o.verbose},
      {"--render", &o.render},
      {"--preview", &o.preview},
      {"--dry-run", &o.dryRun},
      {"--skip-existing", &o.skipExisting},
      {"--html-no-snapshot", &h.noSnapshot},
      {"--html-keep-subset", &h.keepSubset},
      {"--html-capture-animations", &h.captureAnimations},
      {"--html-scroll-reveal", &h.scrollReveal},
      {"--html-download-fonts", &h.downloadFonts},
      {"--html-embed-fonts", &h.embedFonts},
      {"--html-download-images", &h.downloadImages},
      {"--svg-flatten-transforms", &o.formatOptions.svgFlattenTransforms},
      {"--svg-preserve-unknown", &o.formatOptions.svgPreserveUnknown}};
  std::map<std::string, double*> numbers = {{"--render-scale", &o.renderScale},
                                            {"--preview-columns", &o.previewColumns},
                                            {"--html-viewport-width", &h.viewportWidth},
                                            {"--html-viewport-height", &h.viewportHeight},
                                            {"--html-wait-ms", &h.waitMs}};
  bool htmlOptions = false;
  bool snapshotOptions = false;
  bool scaleSpecified = false;
  bool positionalOnly = false;
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (!positionalOnly && arg == "--") {
      positionalOnly = true;
      continue;
    }
    if (!positionalOnly && (arg == "--help" || arg == "-h")) {
      PrintUsage();
      return -1;
    }
    if (positionalOnly || arg.empty() || arg[0] != '-') {
      if (arg.empty()) return ImportArgumentError("input must not be empty");
      if (!o.inputFile.empty()) return ImportArgumentError("only one input may be specified");
      o.inputFile = arg;
      continue;
    }
    std::string inlineValue;
    auto equal = arg.find('=');
    bool hasInlineValue = equal != std::string::npos;
    if (hasInlineValue) {
      inlineValue = arg.substr(equal + 1);
      arg.resize(equal);
    }
    if (arg.rfind("--html-", 0) == 0) {
      htmlOptions = true;
      snapshotOptions |= arg != "--html-no-snapshot";
    }
    auto flag = switches.find(arg);
    if (flag != switches.end()) {
      if (hasInlineValue) return ImportArgumentError(arg + " does not accept a value");
      *flag->second = true;
      continue;
    }
    if (hasInlineValue && (arg == "--no-resolve" || arg == "--svg-no-expand-use" ||
                           arg == "--html-no-inline-icon-fonts")) {
      return ImportArgumentError(arg + " does not accept a value");
    }
    if (arg == "--no-resolve") {
      o.resolve = false;
      continue;
    }
    if (arg == "--svg-no-expand-use") {
      o.formatOptions.svgExpandUse = false;
      continue;
    }
    if (arg == "--html-no-inline-icon-fonts") {
      h.inlineIconFonts = false;
      continue;
    }
    auto str = strings.find(arg);
    auto num = numbers.find(arg);
    if (str == strings.end() && num == numbers.end() && arg != "--images" &&
        arg != "--html-cookie" && arg != "--html-header" && arg != "--font-replacement" &&
        arg != "--html-allow-origin") {
      return ImportArgumentError("unknown option '" + arg + "'");
    }
    if ((hasInlineValue && inlineValue.empty()) ||
        (!hasInlineValue && (i + 1 >= argc || argv[i + 1][0] == '\0' || argv[i + 1][0] == '-'))) {
      return ImportArgumentError(arg + " requires a value");
    }
    std::string value = hasInlineValue ? inlineValue : argv[++i];
    if (arg == "--font-replacement") {
      if (i + 4 >= argc) return ImportArgumentError(arg + " requires five values");
      HTMLImporter::FontReplacement replacement;
      replacement.families = value;
      char* end = nullptr;
      replacement.weight = std::strtof(argv[++i], &end);
      if (*end != '\0' || !std::isfinite(replacement.weight) || replacement.weight < 1 ||
          replacement.weight > 1000) {
        return ImportArgumentError(arg + " weight must be between 1 and 1000");
      }
      replacement.style = argv[++i];
      replacement.targetFamily = argv[++i];
      replacement.targetStyle = argv[++i];
      if (replacement.style != "normal" && replacement.style != "italic" &&
          replacement.style != "oblique") {
        return ImportArgumentError(arg + " style expects normal, italic or oblique");
      }
      if (replacement.targetFamily.empty() || replacement.targetStyle.empty() ||
          replacement.targetFamily.rfind("--", 0) == 0 ||
          replacement.targetStyle.rfind("--", 0) == 0) {
        return ImportArgumentError(arg + " requires a target family and face");
      }
      o.formatOptions.fontReplacements.push_back(std::move(replacement));
      continue;
    }
    if (str != strings.end()) {
      if (arg == "--input" && !o.inputFile.empty()) {
        return ImportArgumentError("only one input may be specified");
      }
      *str->second = value;
    } else if (num != numbers.end()) {
      char* end = nullptr;
      errno = 0;
      auto parsed = std::strtod(value.c_str(), &end);
      if (end == value.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(parsed))
        return ImportArgumentError(arg + " requires a finite number");
      if (arg == "--render-scale") {
        if (parsed <= 0) return ImportArgumentError(arg + " must be positive");
        scaleSpecified = true;
      } else if (std::floor(parsed) != parsed || parsed < (arg == "--html-wait-ms" ? 0 : 1) ||
                 parsed > (arg == "--preview-columns" ? 32 : 2147483647)) {
        return ImportArgumentError(arg + " is outside the supported integer range");
      }
      *num->second = parsed;
    } else if (arg == "--images") {
      if (!ParseImageStorageMode(value, &o.imageStorage)) {
        return ImportArgumentError("invalid --images value '" + value +
                                   "' (expected external or embed)");
      }
    } else if (arg == "--html-allow-origin")
      h.allowOrigins.push_back(value);
    else if (arg == "--html-cookie")
      h.cookies.push_back(value);
    else
      h.headers.push_back(value);
  }
  const bool zipInput =
      !IsHttpUrl(o.inputFile) && ResolveImportFormat({}, o.inputFile, {}) == "zip";
  int result = ValidateInput(o, zipInput);
  if (result != 0) return result;
  result = ValidateCapture(o, zipInput, htmlOptions, snapshotOptions);
  if (result != 0) return result;
  return ValidateOutput(o, zipInput, scaleSpecified);
}

static void WriteString(std::ostream& json, const char* key, const std::string& value) {
  json << ",\"" << key << "\":\"" << EscapeJson(value) << "\"";
}
static void WriteFlag(std::ostream& json, const char* key, bool value) {
  json << ",\"" << key << "\":" << (value ? "true" : "false");
}
static void WriteNumber(std::ostream& json, const char* key, double value) {
  if (value >= 0) json << ",\"" << key << "\":" << value;
}
static void WriteArray(std::ostream& json, const char* key,
                       const std::vector<std::string>& values) {
  json << ",\"" << key << "\":[";
  bool first = true;
  for (const auto& value : values) {
    if (!first) json << ',';
    json << '"' << EscapeJson(value) << '"';
    first = false;
  }
  json << ']';
}

// Only normalized fields cross the process boundary. The Node runtime has no public CLI parser.
std::string ImportRequest(const ImportOptions& o, const std::string& executable) {
  std::ostringstream json;
  json.imbue(std::locale::classic());
  json << std::setprecision(std::numeric_limits<double>::max_digits10);
  // An older v1 runtime would silently ignore the resource restriction.
  if (o.formatOptions.inlineResourcesOnly) {
    json << "{\"version\":2";
    WriteFlag(json, "inlineResourcesOnly", true);
  } else {
    json << "{\"version\":1";
  }
  WriteString(json, "pagxBin", executable);
  WriteString(json, "input", o.inputFile);
  WriteString(json, "format", o.format);
  WriteString(json, "outputFile", o.outputFile);
  WriteString(json, "outputDir", o.outputDir);
  WriteString(json, "outputName", o.outputName);
  WriteString(json, "pagxImages", o.imageStorage == ImageStorageMode::Embed ? "embed" : "external");
  WriteString(json, "pagxImageBaseDir", o.imageBaseDir);
  WriteFlag(json, "doResolve", o.resolve);
  WriteFlag(json, "doRender", o.render);
  WriteFlag(json, "verbose", o.verbose);
  WriteFlag(json, "preview", o.preview);
  WriteFlag(json, "dryRun", o.dryRun);
  WriteFlag(json, "skipExisting", o.skipExisting);
  WriteNumber(json, "scale", o.renderScale);
  WriteNumber(json, "previewColumns", o.previewColumns);
  const auto& h = o.html;
  WriteString(json, "scenario", h.scenario);
  WriteString(json, "checkpoint", h.checkpoint);
  WriteString(json, "batchDir", h.batchDir);
  WriteString(json, "archiveRoot", h.archiveRoot);
  WriteArray(json, "allowOrigins", h.allowOrigins);
  WriteString(json, "browserEngine", h.browserEngine);
  WriteString(json, "fontDir", h.fontDir);
  WriteString(json, "imageDir", h.imageDir);
  WriteString(json, "selector", h.selector);
  WriteFlag(json, "htmlNoSnapshot", h.noSnapshot);
  WriteFlag(json, "keepSubsetHtml", h.keepSubset);
  WriteFlag(json, "inlineIconFonts", h.inlineIconFonts);
  WriteFlag(json, "captureAnimations", h.captureAnimations);
  WriteFlag(json, "scrollReveal", h.scrollReveal);
  WriteFlag(json, "downloadFonts", h.downloadFonts);
  WriteFlag(json, "embedFonts", h.embedFonts);
  WriteFlag(json, "downloadImages", h.downloadImages);
  WriteNumber(json, "viewportWidth", h.viewportWidth);
  WriteNumber(json, "viewportHeight", h.viewportHeight);
  WriteNumber(json, "waitMs", h.waitMs);
  WriteArray(json, "cookies", h.cookies);
  WriteArray(json, "headers", h.headers);
  json << ",\"fontReplacements\":[";
  bool firstReplacement = true;
  for (const auto& replacement : o.formatOptions.fontReplacements) {
    if (!firstReplacement) json << ',';
    json << "{\"families\":\"" << EscapeJson(replacement.families)
         << "\",\"weight\":" << replacement.weight << ",\"style\":\""
         << EscapeJson(replacement.style) << "\",\"targetFamily\":\""
         << EscapeJson(replacement.targetFamily) << "\",\"targetStyle\":\""
         << EscapeJson(replacement.targetStyle) << "\"}";
    firstReplacement = false;
  }
  json << ']';
  std::vector<std::string> svg;
  if (!o.formatOptions.svgExpandUse) svg.emplace_back("--svg-no-expand-use");
  if (o.formatOptions.svgFlattenTransforms) svg.emplace_back("--svg-flatten-transforms");
  if (o.formatOptions.svgPreserveUnknown) svg.emplace_back("--svg-preserve-unknown");
  WriteArray(json, "svgOptions", svg);
  json << '}';
  return json.str();
}

}  // namespace pagx::cli
