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
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "cli/CliUtils.h"
#include "cli/VideoEncoder.h"
#include "cli/VideoFrameSource.h"
#include "pagx/FontConfig.h"
#include "pagx/HTMLExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PPTExporter.h"
#include "pagx/SVGExporter.h"
#include "pagx/VideoExportInternal.h"
#include "pagx/VideoExporter.h"
#include "pagx/types/Color.h"
#include "pagx/utils/OutputView.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/GPU.h"

namespace pagx::cli {

struct ExportOptions {
  std::vector<std::string> inputFiles = {};
  std::string outputFile = {};
  std::string format = {};
  std::string htmlProfile = {};
  HTMLD2COptions d2c = {};
  HTMLRasterBounds rasterBounds = {};
  bool htmlReport = false;
  bool htmlDocument = false;
  bool htmlArtboards = false;
  bool htmlSourceMap = false;
  std::optional<HTMLLayoutMode> htmlLayout;
  std::optional<HTMLTextMode> htmlText;
  std::optional<HTMLGraphicsMode> htmlGraphics;
  bool htmlSemantics = false;
  bool htmlControls = false;
  bool htmlBindings = false;
  bool htmlFitSet = false;
  bool htmlCullSet = false;
  int svgIndent = 2;
  bool svgNoXmlDeclaration = false;
  bool textToPath = false;
  bool htmlExportAnimations = false;
  bool pptBakeUnsupported = true;
  bool pptIgnoreGlyphRuns = false;
  // Sampling options shared with the render command. Zero frame rate means "use the document
  // animation frame rate"; a non-positive duration means "the longest full playback period".
  // State machines require an explicit positive duration.
  VideoFrameRate frameRate = {};
  float duration = -1.0f;
  float scale = 1.0f;
  // Video containers carry no alpha, so the background is drawn by default and must be opaque.
  float bgRed = 1.0f;
  float bgGreen = 1.0f;
  float bgBlue = 1.0f;
  float bgAlpha = 1.0f;
  // Negative crf and an empty preset omit the corresponding ffmpeg option, which encoders like
  // h264_videotoolbox do not accept.
  int crf = 20;
  std::string preset = "medium";
  std::string encoder = {};
  std::vector<std::string> encoderArgs = {};
  std::string ffmpegPath = {};
  bool dryRun = false;
  std::vector<std::string> fontFiles = {};
  std::vector<std::string> fallbacks = {};
  // First option that only a video format understands, so a mismatch can be reported instead of
  // silently ignored.
  std::string firstVideoOnlyOption = {};
  // First vector/PPT option that a video format cannot honor.
  std::string firstNonVideoOption = {};
};

constexpr const char* kCommonUsage = R"(Usage: pagx export [options]

Export a PAGX file to another format.

Options:
  --input <file>              Input PAGX file (required; repeat to add more slides,
                              pptx only). Each --input becomes one slide in the deck.
  --output <file>             Output file (default: <first input>.<format>)
  --format <format>           Output format (svg, pptx, html, mp4; inferred from --output extension)
  --text-to-path              Convert text to path geometry (default: native text)
  --font <path>               Register a font file (repeatable; used by mp4 rendering)
  --fallback <path|name>      Add a fallback font file or system font name (repeatable;
                              used by mp4 rendering)

)";

constexpr const char* kSVGUsage = R"(SVG options:
  --svg-indent <n>            Indentation spaces (default: 2, valid range: 0-16)
  --svg-no-xml-declaration    Omit the <?xml ...?> declaration

)";

constexpr const char* kHTMLUsage = R"(HTML options:
  --html-profile <profile>    fidelity (default) or d2c (editable responsive HTML)
  --html-layout <mode>        source (default) or infer conservative Flex layouts
  --html-text <mode>          preserve (default), editable or authored
  --html-graphics <mode>      render (default) or handoff asset slots
  --html-semantics            Use semantic HTML for recognized layers
  --html-controls             Recognize form controls
  --html-color-bindings       Enable authored CSS color variables
  --html-scope <id>           Isolate an embedded fragment with an ASCII identifier
  --html-cull                 Omit provably covered static siblings
  --html-source-map           Include design definitions and per-instance references
  --html-document             Export the entire canvas as one page (default for fidelity)
  --html-artboards            Export one page per discovered artboard (default for d2c)
  --html-frame <name>         Select matching design frames by exact name
  --html-frame-index <n>      Select one frame by its one-based scene index
  --html-fit <mode>           none (default), auto, rem, vw, scale or zoom
  --html-no-cull              Keep fully covered sibling layers
  --html-min-raster-scale <n> Guaranteed minimum raster pixels/design px for D2C scale fit
  --html-keep-decor           Keep supported decorative layers as HTML/CSS
  --html-icon-max <px>        Largest dimension of an icon placeholder (default: 160)
  --html-svg-icons            Emit supported vectors as reusable SVG symbols
  --html-assets <directory>   Resolve hash: images from this directory
  --html-templates            Include templates for repeated component instances
  --html-names                Include source layer names and page coordinates
  --html-webfont <provider>   none (default) or google
  --html-font-css <url>       Include an HTTP(S) font stylesheet
  --html-report               Print frame dimensions, element counts and diagnostics
  --html-animations           Export the document's animations as CSS @keyframes and
                              animation declarations (default: static frame)

)";

constexpr const char* kPPTUsage = R"(PPT options:
  --ppt-no-bake-unsupported
                              Do not bake layers that use features OOXML cannot
                              represent natively (masks, scrollRect clipping, blend
                              modes outside of Normal/Multiply/Screen/Darken/Lighten,
                              wide-gamut color, and BackgroundBlurStyle) into PNG
                              patches. By default these layers are baked so the slide
                              matches the tgfx renderer; for unsupported blend modes
                              and BackgroundBlurStyle the backdrop beneath the layer
                              is baked too so the composite (or frosted-glass blur)
                              renders correctly, at the cost of turning native content
                              under the patch into pixels. Pass this flag to silently
                              drop those features and emit the layer as editable
                              shapes instead (mask ignored, scrollRect dropped, blend
                              falls back to Normal, wide-gamut clamped to sRGB).
  --ppt-ignore-glyphruns
                              Ignore the GlyphRun geometry carried by Text nodes and
                              emit native, editable PowerPoint text derived from the
                              Text's text attribute instead. By default a Text with
                              GlyphRun data is rendered as custom glyph paths for exact
                              fidelity; pass this flag to trade that fidelity for
                              editable text. Text nodes without GlyphRun data are
                              unaffected. Opposite of --text-to-path; if both are
                              given, --text-to-path wins.

)";

constexpr const char* kMP4Usage =
    R"(MP4 options (requires an external ffmpeg executable: --ffmpeg, $FFMPEG_BIN, or PATH):
  --fps <n|num/den>           Sampling frame rate (default: the integer document animation
                              frame rate, falling back to 60); valid range: 1-120;
                              use 30000/1001 for NTSC; mixed/non-integer document rates
                              require an explicit value
  --duration <seconds>        Sequence length (default: the longest full playback period;
                              static documents produce one frame; state machines require
                              an explicit value)
  --scale <float>             Output scale applied to the document size (default: 1.0;
                              automatically downscaled to the GPU texture limit)
  --background <color>        Opaque background color as #RRGGBB (default: #FFFFFF);
                              mp4 cannot carry alpha
  --crf <0-51>                Constant rate factor (default: 20, lower is better)
  --no-crf                    Do not pass -crf, for encoders without CRF support
  --preset <name>             Encoder preset (default: medium)
  --no-preset                 Do not pass -preset, for encoders without preset support
  --encoder <name>            Encoder (default: libx264; macOS can explicitly select )"
    "h264_videotoolbox)\n"
    R"(  --encoder-args "<args>"      Encoding options only: -b:v, -maxrate, -bufsize, -g,
                              and -x264-params, each followed by one value
  --ffmpeg <path>             ffmpeg executable (default: $FFMPEG_BIN, then PATH)
  --dry-run                   Print the ffmpeg command line instead of encoding

)";

constexpr const char* kExampleUsage = R"(Examples:
  pagx export --input icon.pagx                    # PAGX to icon.svg
  pagx export --input icon.pagx --output out.svg   # PAGX to out.svg
  pagx export --input icon.pagx --output out.pptx  # PAGX to out.pptx
  pagx export --format svg --input icon.pagx       # force SVG output format
  pagx export --format pptx --input icon.pagx      # force PPTX output format
  pagx export --input a.pagx --input b.pagx --output deck.pptx
                                                   # multi-slide deck (one slide per input)
  pagx export --input icon.pagx --svg-indent 4     # 4-space indent
  pagx export --input icon.pagx --text-to-path     # convert text to paths
  pagx export --input icon.pagx --output out.pptx --ppt-no-bake-unsupported
                                                   # keep unsupported features editable
  pagx export --input icon.pagx --output out.pptx --ppt-ignore-glyphruns
                                                   # emit editable text, ignore GlyphRuns
  pagx export --input icon.pagx --output icon.html # PAGX to HTML
  pagx export --input motion.pagx --output out.mp4 --fps 60 --crf 20
                                                   # animated PAGX to MP4
  pagx export --input motion.pagx --output out.mp4 --dry-run
                                                   # print the ffmpeg command line
)";

static void PrintUsage() {
  std::cout << kCommonUsage << kSVGUsage << kHTMLUsage << kPPTUsage << kMP4Usage << kExampleUsage;
}

static void MarkVideoOnlyOption(ExportOptions* options, const char* option) {
  if (options->firstVideoOnlyOption.empty()) {
    options->firstVideoOnlyOption = option;
  }
}

static void MarkNonVideoOption(ExportOptions* options, const char* option) {
  if (options->firstNonVideoOption.empty()) {
    options->firstNonVideoOption = option;
  }
}

static int ParseVideoOption(int argc, char* argv[], int* index, ExportOptions* options,
                            bool* matched) {
  auto& i = *index;
  std::string arg = argv[i];
  *matched = true;
  if (arg == "--fps" && i + 1 < argc) {
    ++i;
    if (!ParseVideoFrameRate(argv[i], &options->frameRate)) {
      std::cerr << "pagx export: error: invalid fps '" << argv[i]
                << "', must be 1-120 or a ratio such as 30000/1001\n";
      return 1;
    }
    MarkVideoOnlyOption(options, "--fps");
  } else if (arg == "--duration" && i + 1 < argc) {
    ++i;
    if (!ParseFloatOption(argv[i], 0.0f, false, &options->duration)) {
      std::cerr << "pagx export: error: invalid duration '" << argv[i]
                << "', must be a positive number of seconds\n";
      return 1;
    }
    MarkVideoOnlyOption(options, "--duration");
  } else if (arg == "--scale" && i + 1 < argc) {
    ++i;
    if (!ParseFloatOption(argv[i], 0.0f, false, &options->scale)) {
      std::cerr << "pagx export: error: invalid scale '" << argv[i] << "'\n";
      return 1;
    }
    MarkVideoOnlyOption(options, "--scale");
  } else if (arg == "--background" && i + 1 < argc) {
    if (!ParseHexColor(argv[++i], &options->bgRed, &options->bgGreen, &options->bgBlue,
                       &options->bgAlpha)) {
      std::cerr << "pagx export: error: invalid color format, expected #RRGGBB or #RRGGBBAA\n";
      return 1;
    }
    MarkVideoOnlyOption(options, "--background");
  } else if (arg == "--crf" && i + 1 < argc) {
    long value = 0;
    ++i;
    if (!ParseIntOption(argv[i], 0, VideoEncoder::MAX_CRF, &value)) {
      std::cerr << "pagx export: error: invalid crf '" << argv[i] << "', must be 0-51\n";
      return 1;
    }
    options->crf = static_cast<int>(value);
    MarkVideoOnlyOption(options, "--crf");
  } else if (arg == "--no-crf") {
    options->crf = -1;
    MarkVideoOnlyOption(options, "--no-crf");
  } else if (arg == "--preset" && i + 1 < argc) {
    options->preset = argv[++i];
    MarkVideoOnlyOption(options, "--preset");
  } else if (arg == "--no-preset") {
    options->preset.clear();
    MarkVideoOnlyOption(options, "--no-preset");
  } else if (arg == "--encoder" && i + 1 < argc) {
    options->encoder = argv[++i];
    MarkVideoOnlyOption(options, "--encoder");
  } else if (arg == "--encoder-args" && i + 1 < argc) {
    std::vector<std::string> extraArgs = {};
    std::string parseError = {};
    if (!SplitArguments(argv[++i], &extraArgs, &parseError)) {
      std::cerr << "pagx export: error: invalid --encoder-args: " << parseError << "\n";
      return 1;
    }
    options->encoderArgs.insert(options->encoderArgs.end(), extraArgs.begin(), extraArgs.end());
    MarkVideoOnlyOption(options, "--encoder-args");
  } else if (arg == "--ffmpeg" && i + 1 < argc) {
    options->ffmpegPath = argv[++i];
    MarkVideoOnlyOption(options, "--ffmpeg");
  } else if (arg == "--dry-run") {
    options->dryRun = true;
    MarkVideoOnlyOption(options, "--dry-run");
  } else {
    *matched = false;
  }
  return 0;
}

static bool ParseHTMLOption(int argc, char* argv[], int& i, ExportOptions& options) {
  const std::string arg = argv[i];
  auto& d = options.d2c;
  if (arg == "--html-animations") options.htmlExportAnimations = true;
  else if (arg == "--html-source-map")
    options.htmlSourceMap = true;
  else if (arg == "--html-document")
    options.htmlDocument = true;
  else if (arg == "--html-artboards")
    options.htmlArtboards = true;
  else if (arg == "--html-semantics")
    options.htmlSemantics = true;
  else if (arg == "--html-controls")
    options.htmlControls = true;
  else if (arg == "--html-color-bindings")
    options.htmlBindings = true;
  else if (arg == "--html-cull" || arg == "--html-no-cull") {
    options.htmlCullSet = true;
    d.cullOccluded = arg == "--html-cull";
  } else if (arg == "--html-keep-decor")
    d.keepDecor = true;
  else if (arg == "--html-svg-icons")
    d.svgIcons = true;
  else if (arg == "--html-templates")
    d.templates = true;
  else if (arg == "--html-names")
    d.names = true;
  else if (arg == "--html-report")
    options.htmlReport = true;
  else {
    if (i + 1 >= argc || std::string(argv[i + 1]).rfind("--", 0) == 0) return false;
    const std::string value = argv[++i];
    if (arg == "--html-profile") {
      if (value != "d2c" && value != "fidelity") return false;
      options.htmlProfile = value;
    } else if (arg == "--html-layout") {
      if (value == "source") options.htmlLayout = HTMLLayoutMode::Source;
      else if (value == "infer")
        options.htmlLayout = HTMLLayoutMode::Infer;
      else
        return false;
    } else if (arg == "--html-text") {
      if (value == "preserve") options.htmlText = HTMLTextMode::Preserve;
      else if (value == "editable")
        options.htmlText = HTMLTextMode::Editable;
      else if (value == "authored")
        options.htmlText = HTMLTextMode::Authored;
      else
        return false;
    } else if (arg == "--html-graphics") {
      if (value == "render") options.htmlGraphics = HTMLGraphicsMode::Render;
      else if (value == "handoff")
        options.htmlGraphics = HTMLGraphicsMode::Handoff;
      else
        return false;
    } else if (arg == "--html-scope") {
      d.scopeId = value;
    } else if (arg == "--html-frame")
      d.frameName = value;
    else if (arg == "--html-frame-index") {
      long n = 0;
      if (!ParseIntOption(argv[i], 1, std::numeric_limits<long>::max(), &n)) return false;
      d.frameIndex = static_cast<size_t>(n);
    } else if (arg == "--html-fit") {
      options.htmlFitSet = true;
      static const std::map<std::string, HTMLD2CFit> fits = {
          {"auto", HTMLD2CFit::Auto},   {"rem", HTMLD2CFit::Rem},   {"vw", HTMLD2CFit::Vw},
          {"scale", HTMLD2CFit::Scale}, {"zoom", HTMLD2CFit::Zoom}, {"none", HTMLD2CFit::None}};
      auto it = fits.find(value);
      if (it == fits.end()) return false;
      d.fit = it->second;
    } else if (arg == "--html-webfont") {
      if (value != "none" && value != "google") return false;
      d.googleFonts = value == "google";
    } else if (arg == "--html-min-raster-scale")
      return ParseFloatOption(argv[i], 0, false, &options.rasterBounds.minimumScale);
    else if (arg == "--html-icon-max")
      return ParseFloatOption(argv[i], 0, false, &d.iconMax);
    else if (arg == "--html-assets")
      d.assetsDirectory = value;
    else if (arg == "--html-font-css")
      d.fontCSS = value;
    else
      return false;
  }
  return true;
}

static int ResolveExportOptions(ExportOptions* options) {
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
  auto* videoFormat = FindVideoFormat(options->format);
  if (videoFormat == nullptr && !options->firstVideoOnlyOption.empty()) {
    std::cerr << "pagx export: error: " << options->firstVideoOnlyOption
              << " is only supported for video formats (mp4)\n";
    return 1;
  }
  if (videoFormat != nullptr && !options->firstNonVideoOption.empty()) {
    std::cerr << "pagx export: error: " << options->firstNonVideoOption
              << " is not supported for video formats (mp4)\n";
    return 1;
  }
  if (videoFormat != nullptr && videoFormat->requiresOpaque && options->bgAlpha < 1.0f) {
    std::cerr << "pagx export: error: " << videoFormat->name
              << " output cannot carry alpha, --background must be opaque\n";
    return 1;
  }
  if (options->outputFile.empty()) {
    options->outputFile = ReplaceExtension(options->inputFiles.front(), options->format);
  }
  return 0;
}

// Rejects a format-scoped flag used with another output format. Silently dropping such a flag would
// produce output the caller did not ask for, so it is treated as a usage error.
static int RejectFlagForFormat(const std::string& flag, const std::string& format,
                               const char* expected) {
  std::cerr << "pagx export: error: " << flag << " only applies to --format " << expected
            << " (got " << format << ")\n";
  return 1;
}

static int ParseOptions(int argc, char* argv[], ExportOptions* options) {
  // Format-scoped flags remember the spelling used, so the error can name the flag instead of a
  // group of flags the caller may not have passed.
  std::string svgFlagUsed = {};
  std::string htmlFlagUsed = {};
  std::string artboardFlagUsed = {};
  std::string pptFlagUsed = {};
  int i = 1;
  while (i < argc) {
    std::string arg = argv[i];
    bool videoOption = false;
    auto videoResult = ParseVideoOption(argc, argv, &i, options, &videoOption);
    if (videoOption) {
      if (videoResult != 0) {
        return videoResult;
      }
      i++;
      continue;
    }
    if (arg.rfind("--html-", 0) == 0) {
      if (!ParseHTMLOption(argc, argv, i, *options)) {
        std::cerr << "pagx export: invalid option or value for " << arg << "\n";
        return 1;
      }
      htmlFlagUsed = arg;
      if (arg == "--html-artboards" || arg == "--html-frame" || arg == "--html-frame-index") {
        artboardFlagUsed = arg;
      }
      MarkNonVideoOption(options, arg.c_str());
    } else if (arg == "--input" && i + 1 < argc) {
      options->inputFiles.emplace_back(argv[++i]);
    } else if (arg == "--output" && i + 1 < argc) {
      options->outputFile = argv[++i];
    } else if (arg == "--format" && i + 1 < argc) {
      options->format = argv[++i];
    } else if (arg == "--svg-indent" && i + 1 < argc) {
      long value = 0;
      ++i;
      if (!ParseIntOption(argv[i], 0, 16, &value)) {
        std::cerr << "pagx export: error: invalid indent '" << argv[i] << "' (must be 0-16)\n";
        return 1;
      }
      options->svgIndent = static_cast<int>(value);
      svgFlagUsed = arg;
      MarkNonVideoOption(options, "--svg-indent");
    } else if (arg == "--svg-no-xml-declaration") {
      options->svgNoXmlDeclaration = true;
      svgFlagUsed = arg;
      MarkNonVideoOption(options, "--svg-no-xml-declaration");
    } else if (arg == "--text-to-path") {
      options->textToPath = true;
      MarkNonVideoOption(options, "--text-to-path");
    } else if (arg == "--ppt-no-bake-unsupported") {
      options->pptBakeUnsupported = false;
      pptFlagUsed = arg;
      MarkNonVideoOption(options, "--ppt-no-bake-unsupported");
    } else if (arg == "--ppt-ignore-glyphruns") {
      options->pptIgnoreGlyphRuns = true;
      pptFlagUsed = arg;
      MarkNonVideoOption(options, "--ppt-ignore-glyphruns");
    } else if (arg == "--font" && i + 1 < argc) {
      options->fontFiles.emplace_back(argv[++i]);
      MarkVideoOnlyOption(options, "--font");
    } else if (arg == "--fallback" && i + 1 < argc) {
      options->fallbacks.emplace_back(argv[++i]);
      MarkVideoOnlyOption(options, "--fallback");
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

  int resolved = ResolveExportOptions(options);
  if (resolved != 0) {
    return resolved;
  }
  if (!svgFlagUsed.empty() && options->format != "svg") {
    return RejectFlagForFormat(svgFlagUsed, options->format, "svg");
  }
  if (!htmlFlagUsed.empty() && options->format != "html") {
    return RejectFlagForFormat(htmlFlagUsed, options->format, "html");
  }
  if (!pptFlagUsed.empty() && options->format != "pptx") {
    return RejectFlagForFormat(pptFlagUsed, options->format, "pptx");
  }
  if (options->htmlDocument && !artboardFlagUsed.empty()) {
    std::cerr << "pagx export: error: --html-document cannot be combined with " << artboardFlagUsed
              << "\n";
    return 1;
  }
  return 0;
}

static void LimitOutputToTextureSize(const PAGXDocument& document, VideoExportOptions* options) {
  if (!std::isfinite(document.width) || !std::isfinite(document.height) || document.width <= 0 ||
      document.height <= 0) {
    return;
  }
  int requestedWidth = 0;
  int requestedHeight = 0;
  if (!ComputeVideoOutputDimensions(document.width, document.height, options->scale, false,
                                    &requestedWidth, &requestedHeight)) {
    return;
  }
  auto device = pag::Devices::MakeDefault();
  if (device == nullptr) {
    return;
  }
  auto* context = pag::Devices::LockContext(device);
  if (context == nullptr || context->gpu() == nullptr || context->gpu()->limits() == nullptr) {
    if (context != nullptr) {
      device->unlock();
    }
    return;
  }
  auto maxTextureSize = context->gpu()->limits()->maxTextureDimension2D;
  device->unlock();
  // Keep the final even-size adjustment within the device limit as well.
  auto maxOutputSize =
      options->padToEvenSize ? maxTextureSize - maxTextureSize % 2 : maxTextureSize;
  if (maxOutputSize <= 0 || (requestedWidth <= maxOutputSize && requestedHeight <= maxOutputSize)) {
    return;
  }
  auto limitedScale = std::min(static_cast<double>(maxOutputSize) / document.width,
                               static_cast<double>(maxOutputSize) / document.height);
  std::cerr << "pagx export: output size " << requestedWidth << "x" << requestedHeight
            << " exceeds maxTextureDimension2D (" << maxTextureSize << "), downscaling\n";
  auto adjustedScale = static_cast<float>(limitedScale);
  // Match ardot's ceil + clamp boundary behavior without letting float rounding exceed the limit.
  while (adjustedScale > 0.0f) {
    int adjustedWidth = 0;
    int adjustedHeight = 0;
    auto validSize = ComputeVideoOutputDimensions(document.width, document.height, adjustedScale,
                                                  false, &adjustedWidth, &adjustedHeight);
    if (validSize && adjustedWidth <= maxOutputSize && adjustedHeight <= maxOutputSize) {
      break;
    }
    adjustedScale = std::nextafter(adjustedScale, 0.0f);
  }
  options->scale = adjustedScale;
}

static FFmpegLocation ResolveFFmpegForExport(const ExportOptions& options) {
  if (!options.dryRun) {
    return FindFFmpeg(options.ffmpegPath);
  }
  FFmpegLocation location = {};
  location.path = options.ffmpegPath;
  if (location.path.empty()) {
    const auto* environmentPath = std::getenv("FFMPEG_BIN");
    if (environmentPath != nullptr) {
      location.path = environmentPath;
    }
  }
  if (location.path.empty()) {
    location.path = "ffmpeg";
  }
  return location;
}

static VideoExportOptions BuildVideoExportOptions(const ExportOptions& options,
                                                  const VideoFormatSpec& format) {
  VideoExportOptions videoOptions = {};
  videoOptions.frameRate = options.frameRate;
  videoOptions.duration = options.duration;
  videoOptions.scale = options.scale;
  videoOptions.background =
      Color{options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha, ColorSpace::SRGB};
  videoOptions.padToEvenSize = format.requiresEvenDimensions;
  return videoOptions;
}

static void PrintSizeNotice(const PAGXDocument& document, const VideoExportOptions& videoOptions,
                            const VideoExporter& exporter, const VideoFormatSpec& format) {
  int requestedWidth = 0;
  int requestedHeight = 0;
  if (!ComputeVideoOutputDimensions(document.width, document.height, videoOptions.scale, false,
                                    &requestedWidth, &requestedHeight)) {
    return;
  }
  if (requestedWidth != exporter.width() || requestedHeight != exporter.height()) {
    std::cerr << "pagx export: " << requestedWidth << "x" << requestedHeight << " rounded up to "
              << exporter.width() << "x" << exporter.height() << " for the " << format.pixelFormat
              << " pixel format\n";
  }
}

static bool WriteMP4Frame(const VideoFrameView& frame, void* context, std::string* errorMsg) {
  return static_cast<VideoEncoder*>(context)->writeFrame(frame.pixels, frame.rowBytes, errorMsg);
}

// Encodes the document's animations into a video file through an external ffmpeg executable. The
// frames come from VideoExporter one at a time and go straight into ffmpeg's stdin, so the whole
// sequence is never held in memory and no codec is linked into pagx.
static int ExportToMP4(const ExportOptions& options, const VideoFormatSpec& format) {
  auto document = LoadVideoDocument(options.inputFiles.front(), options.fontFiles,
                                    options.fallbacks, "pagx export");
  if (document == nullptr) {
    return 1;
  }

  auto location = ResolveFFmpegForExport(options);
  if (location.path.empty()) {
    std::cerr << "pagx export: error: " << location.error << "\n"
              << "pagx export: install ffmpeg (for example 'brew install ffmpeg'), pass "
                 "--ffmpeg <path>, or set FFMPEG_BIN. To write an image sequence instead, use "
                 "'pagx render --frames-dir <dir>'.\n";
    return 1;
  }

  auto videoOptions = BuildVideoExportOptions(options, format);
  LimitOutputToTextureSize(*document, &videoOptions);

  std::string errorMsg = {};
  auto source = VideoFrameSource::Make(document, videoOptions, &errorMsg);
  if (source == nullptr) {
    std::cerr << "pagx export: error: " << errorMsg << "\n";
    return 1;
  }
  const auto& exporter = source->exporter();
  auto width = exporter->width();
  auto height = exporter->height();
  PrintSizeNotice(*document, videoOptions, *exporter, format);

  VideoEncodeOptions encodeOptions = {};
  encodeOptions.width = width;
  encodeOptions.height = height;
  encodeOptions.frameRate = exporter->frameRate();
  encodeOptions.crf = options.crf;
  encodeOptions.preset = options.preset;
  encodeOptions.encoder = options.encoder;
  encodeOptions.extraArgs = options.encoderArgs;
  encodeOptions.outputFile = options.outputFile;

  std::vector<std::string> arguments = {};
  if (!BuildFFmpegCommandLine(location.path, format, encodeOptions, options.outputFile + ".part",
                              &arguments, &errorMsg)) {
    std::cerr << "pagx export: error: " << errorMsg << "\n";
    return 1;
  }
  if (options.dryRun) {
    std::cout << FormatCommandLine(arguments) << "\n";
    return 0;
  }

  auto encoder = VideoEncoder::Start(location.path, format, encodeOptions, &errorMsg);
  if (encoder == nullptr) {
    std::cerr << "pagx export: error: " << errorMsg << "\n";
    return 1;
  }

  auto frameRate = exporter->frameRate();
  auto frameCount = exporter->frameCount();
  if (!RunVideoFrames(*source, "pagx export", "pagx export: error: ", WriteMP4Frame, encoder.get(),
                      &errorMsg)) {
    return 1;
  }
  if (!encoder->finish(&errorMsg)) {
    std::cerr << "pagx export: error: " << errorMsg << "\n";
    return 1;
  }

  auto encoderName = encodeOptions.encoder.empty() ? format.defaultEncoder : encodeOptions.encoder;
  auto durationSeconds =
      static_cast<float>(static_cast<double>(frameCount) / frameRate.framesPerSecond());
  std::cout << "pagx export: wrote " << options.outputFile << " (" << width << "x" << height << ", "
            << FormatVideoFrameRate(frameRate) << " fps, " << durationSeconds << "s, " << frameCount
            << " frames, " << encoderName << ")\n";
  return 0;
}

static int ExportToSVG(const ExportOptions& options) {
  auto document = LoadDocument(options.inputFiles.front(), "pagx export");
  if (document == nullptr) {
    return 1;
  }
  if (!PrepareDocumentForRendering(document.get(), nullptr, "pagx export")) {
    return 1;
  }
  std::string outputViewError;
  if (!CheckOutputViewExportSupport(*document, "SVG", &outputViewError)) {
    std::cerr << "pagx export: error: " << outputViewError << "\n";
    return 1;
  }

  SVGExporter::Options svgOptions = {};
  svgOptions.indent = options.svgIndent;
  svgOptions.xmlDeclaration = !options.svgNoXmlDeclaration;
  svgOptions.convertTextToPath = options.textToPath;

  std::vector<std::string> warnings;
  auto written = SVGExporter::ToFile(*document, options.outputFile, svgOptions, &warnings);
  for (const auto& warning : warnings) {
    PrintWarning("pagx export", warning);
  }
  if (!written) {
    std::cerr << "pagx export: error: failed to write '" << options.outputFile << "'\n";
    return 1;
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
    PrintDiagnostic("pagx export", error);
  }
  const auto importWarnings = document->errors.size();

  std::string errorMsg;
  auto request = HTMLExportRequest::D2C(options.d2c);
  if (options.htmlProfile != "d2c") {
    request.graphics = HTMLGraphicsMode::Render;
    request.layout = HTMLLayoutMode::Source;
    request.text = HTMLTextMode::Preserve;
    request.semantics = options.htmlSemantics;
    request.controls = options.htmlControls;
    request.colorBindings = options.htmlBindings;
    request.artboards = options.htmlArtboards;
    request.sourceMap = options.htmlSourceMap;
    if (!options.htmlFitSet) request.fit = HTMLD2CFit::None;
    if (!options.htmlCullSet) request.cullOccluded = false;
  }
  if (options.htmlDocument) request.artboards = false;
  if (options.htmlLayout) request.layout = *options.htmlLayout;
  if (options.htmlText) request.text = *options.htmlText;
  if (options.htmlGraphics) request.graphics = *options.htmlGraphics;
  HTMLD2CReport report;
  std::vector<std::string> written;
  std::vector<std::string> warnings;
  bool ok = HTMLExporter::ToFiles(*document, options.outputFile, request, options.rasterBounds,
                                  options.htmlExportAnimations, &written,
                                  options.htmlReport ? &report : nullptr, &errorMsg, &warnings);
  constexpr char kHtmlWarningPrefix[] = "HTMLExporter: ";
  for (auto& warning : warnings) {
    if (warning.compare(0, sizeof(kHtmlWarningPrefix) - 1, kHtmlWarningPrefix) == 0) {
      warning.erase(0, sizeof(kHtmlWarningPrefix) - 1);
    }
    PrintWarning("pagx export", warning);
  }
  for (size_t i = importWarnings; i < document->errors.size(); ++i) {
    PrintDiagnostic("pagx export", document->errors[i]);
  }
  for (auto& file : written) std::cout << "pagx export: wrote " << file << "\n";
  if (options.htmlReport) {
    bool select = request.artboards || request.frameIndex || !request.frameName.empty();
    std::cout << "selection=" << (select ? "artboards" : "document") << "\n";
    std::cout << "positioning-conflicts=" << report.positioningConflicts
              << " occluded=" << report.occluded << "\n";
    for (auto& f : report.frames) {
      const char* fit = "none";
      switch (f.fit) {
        case HTMLD2CFit::Rem:
          fit = "rem";
          break;
        case HTMLD2CFit::Vw:
          fit = "vw";
          break;
        case HTMLD2CFit::Scale:
          fit = "scale";
          break;
        case HTMLD2CFit::Zoom:
          fit = "zoom";
          break;
        default:
          break;
      }
      std::cout << "frame=" << f.name << " width=" << f.width << " height=" << f.height
                << " fit=" << fit << " css=" << f.cssClasses << " placeholders=" << f.placeholders
                << " symbols=" << f.svgSymbols << " templates=" << f.templates
                << " svg-fallbacks=" << f.svgFallbacks << "\n";
      for (auto& t : f.tags) std::cout << t.first << '=' << t.second << ' ';
      std::cout << "\n";
      for (auto& msg : f.diagnostics) std::cout << "  " << msg << "\n";
    }
  }
  if (!ok) {
    std::cerr << "pagx export: error: " << (errorMsg.empty() ? "export failed" : errorMsg) << "\n";
  }
  return ok ? 0 : 1;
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
      PrintDiagnostic("pagx export", error);
    }
    auto errorCount = document->errors.size();
    if (!PrepareDocumentForRendering(document.get(), nullptr, "pagx export")) {
      return 1;
    }
    if (document->errors.size() != errorCount) {
      std::cerr << "pagx export: error: layout failed for '" << inputFile << "'\n";
      return 1;
    }
    std::string outputViewError;
    if (!CheckOutputViewExportSupport(*document, "PPT", &outputViewError)) {
      std::cerr << "pagx export: error: " << inputFile << ": " << outputViewError << "\n";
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

  auto* videoFormat = FindVideoFormat(options.format);
  if (videoFormat != nullptr) {
    return ExportToMP4(options, *videoFormat);
  }

  std::cerr << "pagx export: error: unsupported format '" << options.format << "'\n";
  return 1;
}

}  // namespace pagx::cli
