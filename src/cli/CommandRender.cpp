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

#include "cli/CommandRender.h"
#include <libxml/parser.h>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <variant>
#include <vector>
#include "cli/CliUtils.h"
#ifdef PAG_BUILD_VIDEO_EXPORTER
#include "cli/VideoFrameSource.h"
#endif
#include "cli/XPathQuery.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGXDocument.h"
#include "pagx/SystemFonts.h"
#include "pagx/VideoExporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Node.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/ReferenceScene.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Color.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/ImageInfo.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Stream.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/gpu/GPU.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/vectors/Ellipse.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Polystar.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/Repeater.h"
#include "tgfx/layers/vectors/RoundCorner.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/StrokeStyle.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/TrimPath.h"

namespace pagx::cli {

struct RenderOptions {
  std::string inputFile = {};
  std::string outputFile = {};
  std::string format = "png";
  float scale = 1.0f;
  bool hasCrop = false;
  float cropX = 0.0f;
  float cropY = 0.0f;
  float cropWidth = 0.0f;
  float cropHeight = 0.0f;
  int quality = 100;
  bool hasBackground = false;
  float bgRed = 0.0f;
  float bgGreen = 0.0f;
  float bgBlue = 0.0f;
  float bgAlpha = 0.0f;
  std::string id = {};
  std::string xpath = {};
  std::vector<std::string> fontFiles = {};
  std::vector<std::string> fallbacks = {};
  // When set, the document's animations are evaluated at this playback time (in seconds) and the
  // resulting frame is rendered through the runtime animation path (PAGScene + PAGTimeline) rather
  // than the static layer-tree path. Negative means "no time requested" (static render).
  bool hasTime = false;
  double timeSeconds = 0;
  bool svgReference = false;
  std::string svgSourceWitness = {};
  bool svgSourceMetadataOnly = false;
  bool svgNoAnimation = false;
  bool svgSelectionSet = false;
  SVGAnimationOptions svgAnimation = {};
  // When set, the document's animations are sampled into an image sequence written to this
  // directory. The scene and surface are built once and reused for every frame.
  std::string framesDir = {};
  // Sampling frame rate for --frames-dir. Zero uses one consistent integer document rate; mixed or
  // non-integer document rates must be overridden explicitly.
  VideoFrameRate frameRate = {};
  // Sequence length in seconds for --frames-dir. Negative means the longest full playback period,
  // or one frame for a static document. State machines require an explicit positive duration.
  float duration = -1.0f;
  // Whether --output was given explicitly, so --frames-dir can reject the combination.
  bool hasOutput = false;
};

static void PrintRenderUsage() {
  std::cout
      << "Usage: pagx render [options] <file.pagx>\n"
      << "\n"
      << "Options:\n"
      << "  -o, --output <path>       Output file path (default: input path with format "
         "extension)\n"
      << "  --format png|webp|jpg     Output format (default: png)\n"
      << "  --scale <float>           Scale factor (default: 1.0)\n"
      << "  --time <seconds>          Evaluate animations at this playback time and render that "
         "frame\n"
      << "  --svg-reference           Render the selected source state without host "
         "initialization\n"
      << "  --svg-source-witness <path>\n"
      << "                            Write independently prepared source frame JSON\n"
      << "  --svg-source-metadata-only\n"
      << "                            Prepare source witness without GPU rendering or image "
         "output\n"
      << "  --svg-no-animation        Use the template static reference without evaluating clocks\n"
      << "  --svg-animation <id>      Select one root Animation for the SVG reference\n"
      << "  --svg-all-animations      Select all root Animations for the SVG reference\n"
      << "  --frames-dir <dir>        Render the animations as an image sequence into <dir>, "
         "reusing\n"
      << "                            one scene for every frame\n"
      << "  --fps <n|num/den>         Sampling frame rate for --frames-dir (default: the integer\n"
      << "                            document's animation frame rate; mixed/non-integer document\n"
      << "                            rates require an explicit --fps; use 30000/1001 for NTSC)\n"
      << "  --duration <seconds>      Sequence length for --frames-dir (default: the longest\n"
      << "                            full playback period; static documents produce one frame;\n"
      << "                            state machines require an explicit value)\n"
      << "  --crop <x,y,w,h>          Crop region in document coordinates\n"
      << "  --id <id>                 Render only the Layer with the specified id\n"
      << "  --xpath <expr>            Render only the Layer matched by XPath expression\n"
      << "  --quality <0-100>         Encoding quality (default: 100)\n"
      << "  --background <color>      Background color (hex: #RRGGBB or #RRGGBBAA)\n"
      << "  --font <path>             Register a font file (can be specified multiple times)\n"
      << "  --fallback <path|name>    Add a fallback font file or system font name (can be\n"
         "                            specified multiple times)\n";
}

static bool ParseCrop(const std::string& cropStr, float* x, float* y, float* w, float* h) {
  // Expected format: x,y,w,h
  char* end = nullptr;
  const char* str = cropStr.c_str();
  *x = strtof(str, &end);
  if (end == str || *end != ',') {
    return false;
  }
  str = end + 1;
  *y = strtof(str, &end);
  if (end == str || *end != ',') {
    return false;
  }
  str = end + 1;
  *w = strtof(str, &end);
  if (end == str || *end != ',') {
    return false;
  }
  str = end + 1;
  *h = strtof(str, &end);
  if (end == str || (*end != '\0' && *end != ' ')) {
    return false;
  }
  return *w > 0 && *h > 0;
}

// Returns 0 on success, -1 if help was printed, 1 on error.
static int ParseRenderOptions(int argc, char* argv[], RenderOptions* options) {
  int i = 1;
  while (i < argc) {
    std::string arg = argv[i];
    if ((arg == "-o" || arg == "--output") && i + 1 < argc) {
      options->outputFile = argv[++i];
      options->hasOutput = true;
    } else if (arg == "--frames-dir" && i + 1 < argc) {
      options->framesDir = argv[++i];
    } else if (arg == "--fps" && i + 1 < argc) {
      ++i;
      if (!ParseVideoFrameRate(argv[i], &options->frameRate)) {
        CommandError("pagx render")
            << "invalid fps '" << argv[i] << "', must be 1-120 or a ratio such as 30000/1001\n";
        return 1;
      }
    } else if (arg == "--duration" && i + 1 < argc) {
      ++i;
      if (!ParseFloatOption(argv[i], 0.0f, false, &options->duration)) {
        CommandError("pagx render")
            << "invalid duration '" << argv[i] << "', must be a positive number of seconds\n";
        return 1;
      }
    } else if (arg == "--format" && i + 1 < argc) {
      options->format = argv[++i];
      if (options->format != "png" && options->format != "webp" && options->format != "jpg") {
        CommandError("pagx render") << "unsupported format '" << options->format << "'\n";
        return 1;
      }
    } else if (arg == "--scale" && i + 1 < argc) {
      ++i;
      if (!ParseFloatOption(argv[i], 0.0f, false, &options->scale)) {
        CommandError("pagx render") << "invalid scale '" << argv[i] << "'\n";
        return 1;
      }
    } else if (arg == "--time" && i + 1 < argc) {
      char* endPtr = nullptr;
      errno = 0;
      options->timeSeconds = strtod(argv[++i], &endPtr);
      if (errno != 0 || endPtr == argv[i] || *endPtr != '\0' ||
          !std::isfinite(options->timeSeconds) || options->timeSeconds < 0 ||
          options->timeSeconds >= static_cast<double>(std::numeric_limits<int64_t>::max()) / 1e6) {
        std::cerr << "pagx render: invalid time '" << argv[i] << "', must be a non-negative number "
                  << "of seconds\n";
        return 1;
      }
      options->hasTime = true;
    } else if (arg == "--svg-reference") {
      options->svgReference = true;
    } else if (arg == "--svg-source-witness" && i + 1 < argc) {
      if (!options->svgSourceWitness.empty()) {
        std::cerr << "pagx render: duplicate source witness output\n";
        return 1;
      }
      options->svgSourceWitness = argv[++i];
      if (options->svgSourceWitness.empty()) {
        std::cerr << "pagx render: source witness requires an output path\n";
        return 1;
      }
    } else if (arg == "--svg-source-metadata-only") {
      options->svgSourceMetadataOnly = true;
    } else if (arg == "--svg-no-animation") {
      options->svgNoAnimation = true;
    } else if (arg == "--svg-animation" && i + 1 < argc) {
      if (options->svgSelectionSet) {
        std::cerr << "pagx render: duplicate SVG animation selection\n";
        return 1;
      }
      options->svgSelectionSet = true;
      options->svgAnimation.selection = SVGAnimationSelection::Named;
      options->svgAnimation.animationId = argv[++i];
    } else if (arg == "--svg-all-animations") {
      if (options->svgSelectionSet) {
        std::cerr << "pagx render: duplicate SVG animation selection\n";
        return 1;
      }
      options->svgSelectionSet = true;
      options->svgAnimation.selection = SVGAnimationSelection::All;
    } else if (arg == "--crop" && i + 1 < argc) {
      options->hasCrop = true;
      if (!ParseCrop(argv[++i], &options->cropX, &options->cropY, &options->cropWidth,
                     &options->cropHeight)) {
        CommandError("pagx render") << "invalid crop format, expected x,y,w,h\n";
        return 1;
      }
    } else if (arg == "--quality" && i + 1 < argc) {
      long value = 0;
      ++i;
      if (!ParseIntOption(argv[i], 0, 100, &value)) {
        CommandError("pagx render") << "invalid quality '" << argv[i] << "', must be 0-100\n";
        return 1;
      }
      options->quality = static_cast<int>(value);
    } else if (arg == "--background" && i + 1 < argc) {
      options->hasBackground = true;
      if (!ParseHexColor(argv[++i], &options->bgRed, &options->bgGreen, &options->bgBlue,
                         &options->bgAlpha)) {
        CommandError("pagx render") << "invalid color format, expected #RRGGBB or #RRGGBBAA\n";
        return 1;
      }
    } else if (arg == "--id" && i + 1 < argc) {
      options->id = argv[++i];
    } else if (arg == "--xpath" && i + 1 < argc) {
      options->xpath = argv[++i];
    } else if (arg == "--font" && i + 1 < argc) {
      options->fontFiles.push_back(argv[++i]);
    } else if (arg == "--fallback" && i + 1 < argc) {
      options->fallbacks.push_back(argv[++i]);
    } else if (arg == "--help" || arg == "-h") {
      PrintRenderUsage();
      return -1;
    } else if (arg[0] == '-') {
      CommandError("pagx render") << "unknown option '" << arg << "'\n";
      return 1;
    } else {
      options->inputFile = arg;
    }
    i++;
  }
  if (!options->id.empty() && !options->xpath.empty()) {
    CommandError("pagx render") << "--id and --xpath are mutually exclusive\n";
    return 1;
  }
  if ((!options->svgSourceWitness.empty() || options->svgSourceMetadataOnly) &&
      !options->svgReference) {
    std::cerr << "pagx render: source witness options require --svg-reference\n";
    return 1;
  }
  if (options->svgSourceMetadataOnly && options->svgSourceWitness.empty()) {
    std::cerr << "pagx render: --svg-source-metadata-only requires --svg-source-witness\n";
    return 1;
  }
  if ((options->svgNoAnimation || options->svgSelectionSet) && !options->svgReference) {
    std::cerr << "pagx render: SVG state options require --svg-reference\n";
    return 1;
  }
  if (options->svgNoAnimation && (options->hasTime || options->svgSelectionSet)) {
    std::cerr << "pagx render: --svg-no-animation cannot be combined with time or selection\n";
    return 1;
  }
  if (options->svgReference &&
      (options->hasCrop || !options->id.empty() || !options->xpath.empty())) {
    std::cerr << "pagx render: --svg-reference requires the complete document canvas\n";
    return 1;
  }
  if (options->hasTime && (!options->id.empty() || !options->xpath.empty())) {
    CommandError("pagx render") << "--time cannot be combined with --id / --xpath\n";
    return 1;
  }
  if (options->hasTime && options->hasCrop) {
    // The animated render path skips the crop pipeline (it samples the timeline at a single
    // frame and writes the full document bounds), so combining these would silently ignore the
    // crop region. Reject the combination so the user notices instead of getting a full-frame
    // output.
    CommandError("pagx render") << "--time cannot be combined with --crop\n";
    return 1;
  }
  if (!options->framesDir.empty()) {
    if (options->hasTime) {
      CommandError("pagx render") << "--frames-dir cannot be combined with --time\n";
      return 1;
    }
    if (!options->id.empty() || !options->xpath.empty()) {
      CommandError("pagx render") << "--frames-dir cannot be combined with --id / --xpath\n";
      return 1;
    }
    if (options->hasCrop) {
      CommandError("pagx render") << "--frames-dir cannot be combined with --crop\n";
      return 1;
    }
    if (options->hasOutput) {
      CommandError("pagx render") << "--frames-dir writes a sequence, it cannot be combined with "
                                     "--output\n";
      return 1;
    }
  } else if (options->frameRate.frameRateNumerator != 0 || options->duration > 0.0f) {
    CommandError("pagx render") << "--fps and --duration require --frames-dir\n";
    return 1;
  }
  if (options->inputFile.empty()) {
    CommandError("pagx render") << "missing input file\n";
    return 1;
  }
  if (options->outputFile.empty()) {
    auto dot = options->inputFile.rfind('.');
    auto base = dot != std::string::npos ? options->inputFile.substr(0, dot) : options->inputFile;
    options->outputFile = base + "." + options->format;
  }
  if (!options->svgSourceWitness.empty()) {
    auto witnessPath = std::filesystem::absolute(options->svgSourceWitness).lexically_normal();
    auto imagePath = std::filesystem::absolute(options->outputFile).lexically_normal();
    auto inputPath = std::filesystem::absolute(options->inputFile).lexically_normal();
    if (witnessPath == imagePath || witnessPath == inputPath) {
      std::cerr << "pagx render: source witness must not replace the image output or input file\n";
      return 1;
    }
  }
  return 0;
}

static tgfx::EncodedFormat GetEncodedFormat(const std::string& format) {
  if (format == "webp") {
    return tgfx::EncodedFormat::WEBP;
  }
  if (format == "jpg") {
    return tgfx::EncodedFormat::JPEG;
  }
  return tgfx::EncodedFormat::PNG;
}

static bool WriteDataToFile(const std::string& filePath, const std::shared_ptr<tgfx::Data>& data) {
  FILE* file = fopen(filePath.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  auto written = fwrite(data->data(), 1, data->size(), file);
  auto closeResult = fclose(file);
  return written == data->size() && closeResult == 0;
}

#ifdef PAG_BUILD_VIDEO_EXPORTER
struct ImageFrameContext {
  int width = 0;
  int height = 0;
  tgfx::EncodedFormat format = tgfx::EncodedFormat::PNG;
  int quality = 100;
  std::string framesDir = {};
  std::string extension = {};
  int fileNameWidth = 6;
  std::vector<std::string> writtenFiles = {};
};

static bool WriteImageFrame(const VideoFrameView& frame, void* context, std::string* errorMsg) {
  auto* output = static_cast<ImageFrameContext*>(context);
  auto frameInfo = tgfx::ImageInfo::Make(output->width, output->height, tgfx::ColorType::RGBA_8888,
                                         tgfx::AlphaType::Premultiplied, frame.rowBytes);
  tgfx::Pixmap pixmap(frameInfo, frame.pixels);
  auto encodedData = tgfx::ImageCodec::Encode(pixmap, output->format, output->quality);
  if (encodedData == nullptr) {
    *errorMsg = "failed to encode frame " + std::to_string(frame.index);
    return false;
  }
  std::ostringstream fileName = {};
  fileName << "f_" << std::setw(output->fileNameWidth) << std::setfill('0') << frame.index << "."
           << output->extension;
  auto outputPath = output->framesDir + "/" + fileName.str();
  auto temporaryPath = outputPath + ".tmp";
  std::error_code error = {};
  if (!WriteDataToFile(temporaryPath, encodedData)) {
    std::filesystem::remove(temporaryPath, error);
    *errorMsg = "failed to write frame " + std::to_string(frame.index);
    return false;
  }
  std::filesystem::rename(temporaryPath, outputPath, error);
  if (error) {
    std::error_code cleanupError = {};
    std::filesystem::remove(temporaryPath, cleanupError);
    *errorMsg = "failed to publish frame " + std::to_string(frame.index) + ": " + error.message();
    return false;
  }
  output->writtenFiles.emplace_back(std::move(outputPath));
  return true;
}
#endif

// Renders a single animation frame through the runtime animation path. The document's top-level
// timelines are all seeked to `options.timeSeconds` and applied before drawing, and the timelines
// mounted on Composition slots are advanced by the same amount from a fresh scene, so an animated
// element's alpha / position / color reflect that playback time. Static documents (no animations)
// fall through to a plain draw, which is equivalent to the layer-tree path at the default state.
static tgfx::Bitmap RenderAnimatedFrame(const std::shared_ptr<PAGXDocument>& document,
                                        const RenderOptions& options) {
  auto scene = PAGScene::Make(document);
  if (scene == nullptr) {
    CommandError("pagx render") << "failed to build animation scene\n";
    return {};
  }

  auto timeUs = static_cast<int64_t>(llround(static_cast<double>(options.timeSeconds) * 1e6));
  for (const auto& id : scene->getAnimationIds()) {
    auto animation = scene->getAnimation(id);
    if (animation == nullptr) {
      continue;
    }
    animation->setCurrentTime(timeUs);
    animation->apply(1.0f);
  }
  // Composition timelines are not reachable through getAnimation(); the scene drives them through
  // advanceAndApply(), which also applies each slot's evaluationOffset and skips paused timelines.
  // A freshly built scene starts every slot at time 0, so advancing by timeUs lands on the target.
  scene->advanceAndApply(timeUs);

  int outputWidth = static_cast<int>(ceilf(document->width * options.scale));
  int outputHeight = static_cast<int>(ceilf(document->height * options.scale));
  if (outputWidth <= 0 || outputHeight <= 0) {
    CommandError("pagx render") << "output dimensions are zero\n";
    return {};
  }

  auto surface = PAGSurface::MakeOffscreen(outputWidth, outputHeight);
  if (surface == nullptr) {
    CommandError("pagx render") << "failed to create surface (" << outputWidth << "x"
                                << outputHeight << ")\n";
    return {};
  }

  auto* displayOptions = scene->getDisplayOptions();
  displayOptions->setZoomScale(options.scale);
  if (options.hasBackground) {
    displayOptions->setBackgroundColor(
        Color{options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha, ColorSpace::SRGB});
  }

  if (!scene->draw(surface)) {
    CommandError("pagx render") << "failed to draw animation scene\n";
    return {};
  }

  tgfx::Bitmap bitmap(outputWidth, outputHeight, false, false);
  if (bitmap.isEmpty()) {
    CommandError("pagx render") << "failed to allocate bitmap\n";
    return {};
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.writablePixels(), pixmap.rowBytes())) {
    CommandError("pagx render") << "failed to read pixels from surface\n";
    return {};
  }
  return bitmap;
}

class SourceJSONWriter {
 public:
  explicit SourceJSONWriter(size_t maximum) : maximum(maximum) {
  }

  void append(const std::string& value) {
    if (failed || value.size() > maximum - output.size()) {
      failed = true;
      return;
    }
    output += value;
  }

  void string(const std::string& value) {
    if (value.size() > maximum - output.size()) {
      failed = true;
      return;
    }
    append("\"" + EscapeJson(value) + "\"");
  }

  void number(double value) {
    if (!std::isfinite(value)) {
      failed = true;
      return;
    }
    char buffer[32] = {};
    snprintf(buffer, sizeof(buffer), "%.17g", value);
    append(buffer);
  }

  void integer(int64_t value) {
    if (value < -9007199254740991LL || value > 9007199254740991LL) {
      failed = true;
      return;
    }
    append(std::to_string(value));
  }

  void matrix(const tgfx::Matrix& value) {
    if (value.hasPerspective()) {
      failed = true;
      return;
    }
    append("[");
    const float components[] = {value.getScaleX(), value.getSkewY(),      value.getSkewX(),
                                value.getScaleY(), value.getTranslateX(), value.getTranslateY()};
    for (size_t index = 0; index < 6; index++) {
      if (index > 0) append(",");
      number(components[index]);
    }
    append("]");
  }

  void rect(const tgfx::Rect& value) {
    append("{\"x\":");
    number(value.left);
    append(",\"y\":");
    number(value.top);
    append(",\"width\":");
    number(value.width());
    append(",\"height\":");
    number(value.height());
    append("}");
  }

  bool ok() const {
    return !failed;
  }

  const std::string& result() const {
    return output;
  }

 private:
  size_t maximum = 0;
  std::string output = {};
  bool failed = false;
};

static const char* SVGRootSelectionName(const RenderOptions& options) {
  switch (options.svgAnimation.selection) {
    case SVGAnimationSelection::Named:
      return "named";
    case SVGAnimationSelection::All:
      return "all";
    default:
      return "default";
  }
}

static const char* SourceLoopName(LoopMode loop) {
  switch (loop) {
    case LoopMode::Once:
      return "once";
    case LoopMode::Loop:
      return "loop";
    case LoopMode::PingPong:
      return "pingPong";
  }
  return "invalid";
}

template <typename T>
static bool CollectSourceKeyTimes(const Channel* channel, float frameRate, int64_t durationUs,
                                  std::set<int64_t>* result) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  for (const auto& key : typed->keyframes) {
    int64_t timeUs = 0;
    if (!FramesToUsChecked(key.time, frameRate, &timeUs)) return false;
    if (timeUs >= 0 && timeUs <= durationUs) result->insert(timeUs);
  }
  return true;
}

static bool CollectSourceKeyTimes(const Channel* channel, float frameRate, int64_t durationUs,
                                  std::set<int64_t>* result) {
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return CollectSourceKeyTimes<float>(channel, frameRate, durationUs, result);
    case ChannelValueType::Bool:
      return CollectSourceKeyTimes<bool>(channel, frameRate, durationUs, result);
    case ChannelValueType::Int:
      return CollectSourceKeyTimes<int>(channel, frameRate, durationUs, result);
    case ChannelValueType::String:
      return CollectSourceKeyTimes<std::string>(channel, frameRate, durationUs, result);
    case ChannelValueType::ImageRef:
      return CollectSourceKeyTimes<ImageRef>(channel, frameRate, durationUs, result);
    case ChannelValueType::Color:
      return CollectSourceKeyTimes<Color>(channel, frameRate, durationUs, result);
    case ChannelValueType::Matrix:
      return CollectSourceKeyTimes<Matrix>(channel, frameRate, durationUs, result);
    case ChannelValueType::PAGImage:
      return CollectSourceKeyTimes<std::shared_ptr<PAGImage>>(channel, frameRate, durationUs,
                                                              result);
    case ChannelValueType::Matrix3D:
      return CollectSourceKeyTimes<Matrix3D>(channel, frameRate, durationUs, result);
  }
  return false;
}

static bool WriteSourceClocks(SourceJSONWriter* json, const ReferenceScene& scene,
                              int64_t elapsedUs) {
  json->append("[");
  bool first = true;
  for (const auto& driver : scene.drivers()) {
    int64_t durationUs = 0, contentTimeUs = 0;
    if (!AnimationDurationUs(driver.animation, &durationUs) ||
        !ResolveAnimationContentTime(driver.animation, driver.playing ? elapsedUs : 0,
                                     driver.offsetUs, &contentTimeUs))
      return false;
    std::set<int64_t> keys = {};
    auto targets =
        ResolveAnimationTargets(driver.animation, driver.runtimeBinding, driver.contextDoc);
    for (const auto& target : targets) {
      for (const auto* channel : target.second) {
        if (channel == nullptr ||
            !CollectSourceKeyTimes(channel, driver.animation->frameRate, durationUs, &keys)) {
          return false;
        }
      }
    }
    if (!first) json->append(",");
    first = false;
    json->append("{\"id\":");
    json->string(driver.instancePath + "/driver/" + std::to_string(driver.driverOrdinal));
    json->append(",\"animationId\":");
    json->string(driver.animation->id);
    json->append(",\"instancePath\":");
    json->string(driver.instancePath);
    json->append(",\"parentId\":null,\"scope\":");
    json->string(driver.timeline == nullptr ? "root" : "nested");
    json->append(",\"durationUs\":");
    json->integer(durationUs);
    json->append(",\"frameRate\":");
    json->number(driver.animation->frameRate);
    json->append(",\"loop\":");
    json->string(SourceLoopName(driver.animation->loop));
    json->append(",\"evaluationOffsetUs\":");
    json->integer(driver.offsetUs);
    json->append(",\"initialElapsedUs\":0,\"playing\":");
    json->append(driver.playing ? "true" : "false");
    json->append(",\"contentTimeUs\":");
    json->integer(contentTimeUs);
    json->append(",\"keyTimesUs\":[");
    bool firstKey = true;
    for (auto key : keys) {
      if (!firstKey) json->append(",");
      firstKey = false;
      json->integer(key);
    }
    json->append("]}");
  }
  json->append("]");
  return json->ok();
}

struct SourceFontEntry {
  const Font* font = nullptr;
  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
  std::string id = {};
};

struct SourceGlyphRef {
  const Font* font = nullptr;
  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
  uint16_t glyphId = 0;
  size_t glyphOrdinal = 0;
  size_t runBase = 0;
  size_t runIndex = 0;
  size_t runGlyphCount = 0;
  float fontSize = 0.0f;
};

struct SourceRepeaterCopy {
  const Repeater* repeater = nullptr;
  size_t copyIndex = 0;
};

struct SourceDrawContext {
  SourceJSONWriter* json = nullptr;
  const PAGXDocument* document = nullptr;
  const ReferenceSceneFrame* frame = nullptr;
  const RuntimeBinding* binding = nullptr;
  const RenderOptions* options = nullptr;
  const std::vector<Element*>* layerContents = nullptr;
  const std::vector<ShapeGeometryOverride>* shapeOverrides = nullptr;
  std::string instancePath = {};
  std::string layerPath = {};
  tgfx::Matrix layerMatrix = tgfx::Matrix::I();
  float layerAlpha = 1.0f;
  bool layerDependent = false;
  Rect canvas = {};
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  bool first = true;
  size_t layerCopyOrdinal = 0;
  std::vector<SourceRepeaterCopy> copies = {};
  std::vector<SourceFontEntry> fonts = {};
};

static std::string SourceFontResourceId(SourceDrawContext* context, const Font* font) {
  if (context == nullptr || font == nullptr) {
    return {};
  }
  for (const auto& entry : context->fonts) {
    if (entry.font == font && entry.typeface == nullptr) {
      return entry.id;
    }
  }
  std::string id = "source-font-" + std::to_string(context->fonts.size());
  SourceFontEntry entry = {};
  entry.font = font;
  entry.id = id;
  context->fonts.push_back(std::move(entry));
  return id;
}

static std::string SourceFontResourceId(SourceDrawContext* context,
                                        const std::shared_ptr<tgfx::Typeface>& typeface) {
  if (context == nullptr || typeface == nullptr) {
    return {};
  }
  for (const auto& entry : context->fonts) {
    if (entry.typeface == typeface) {
      return entry.id;
    }
  }
  std::string id = "source-font-" + std::to_string(context->fonts.size());
  SourceFontEntry entry = {};
  entry.typeface = typeface;
  entry.id = id;
  context->fonts.push_back(std::move(entry));
  return id;
}

struct SourceGeometryEntry {
  const Element* element = nullptr;
  const Element* source = nullptr;
  Matrix transform = {};
};

static std::string SourceElementPath(const std::vector<Element*>& elements, const Element* target,
                                     const std::string& prefix) {
  if (target == nullptr) {
    return {};
  }
  for (size_t index = 0; index < elements.size(); ++index) {
    const auto* element = elements[index];
    if (element == nullptr) {
      continue;
    }
    std::string path = prefix + "/element[" + std::to_string(index) + "]";
    if (element == target) {
      return path;
    }
    if (element->nodeType() == NodeType::Group) {
      auto nested = SourceElementPath(static_cast<const Group*>(element)->elements, target, path);
      if (!nested.empty()) {
        return nested;
      }
    } else if (element->nodeType() == NodeType::TextBox) {
      auto nested = SourceElementPath(static_cast<const TextBox*>(element)->elements, target, path);
      if (!nested.empty()) {
        return nested;
      }
    }
  }
  return {};
}

static const std::vector<ShapeGeometryOverride> kEmptyShapeOverrides = {};

static bool SourceElementTGFXPath(const Element* element,
                                  const std::vector<ShapeGeometryOverride>& overrides,
                                  tgfx::Path* result) {
  if (element == nullptr || result == nullptr) {
    return false;
  }
  return ShapeElementToTGFXPath(element, overrides, result);
}

static void CollectRuntimeShapeOverrides(const RuntimeBinding* binding,
                                         const std::vector<Element*>& elements,
                                         std::vector<ShapeGeometryOverride>* overrides) {
  if (binding == nullptr || overrides == nullptr) {
    return;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Rectangle) {
      auto runtime = binding->get<tgfx::Rectangle>(element);
      if (runtime == nullptr) {
        continue;
      }
      ShapeGeometryOverride override = {};
      override.target = element;
      override.hasPosition = true;
      override.position.x = runtime->position().x;
      override.position.y = runtime->position().y;
      override.hasSize = true;
      override.size.width = runtime->size().width;
      override.size.height = runtime->size().height;
      override.hasRoundness = true;
      override.roundness = runtime->roundness()[0];
      overrides->push_back(override);
    } else if (element->nodeType() == NodeType::Ellipse) {
      auto runtime = binding->get<tgfx::Ellipse>(element);
      if (runtime == nullptr) {
        continue;
      }
      ShapeGeometryOverride override = {};
      override.target = element;
      override.hasPosition = true;
      override.position.x = runtime->position().x;
      override.position.y = runtime->position().y;
      override.hasSize = true;
      override.size.width = runtime->size().width;
      override.size.height = runtime->size().height;
      overrides->push_back(override);
    } else if (element->nodeType() == NodeType::Polystar) {
      auto runtime = binding->get<tgfx::Polystar>(element);
      if (runtime == nullptr) {
        continue;
      }
      ShapeGeometryOverride override = {};
      override.target = element;
      override.hasPosition = true;
      override.position.x = runtime->position().x;
      override.position.y = runtime->position().y;
      override.hasPolystar = true;
      override.polystar.pointCount = runtime->pointCount();
      override.polystar.outerRadius = runtime->outerRadius();
      override.polystar.innerRadius = runtime->innerRadius();
      override.polystar.rotation = runtime->rotation();
      override.polystar.outerRoundness = runtime->outerRoundness();
      override.polystar.innerRoundness = runtime->innerRoundness();
      overrides->push_back(override);
    } else if (element->nodeType() == NodeType::Group ||
               element->nodeType() == NodeType::TextBox) {
      CollectRuntimeShapeOverrides(binding, static_cast<const Group*>(element)->elements,
                                   overrides);
    }
  }
}

static void ApplyRuntimeModifierOverrides(const RuntimeBinding* binding,
                                          const std::vector<Element*>& elements,
                                          ModifierResolver* resolver) {
  if (binding == nullptr || resolver == nullptr) {
    return;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TrimPath) {
      auto runtime = binding->get<tgfx::TrimPath>(element);
      if (runtime != nullptr) {
        resolver->setTrimOverride(static_cast<const TrimPath*>(element), runtime->start(),
                                  runtime->end(), runtime->offset());
      }
    } else if (element->nodeType() == NodeType::RoundCorner) {
      auto runtime = binding->get<tgfx::RoundCorner>(element);
      if (runtime != nullptr) {
        resolver->setCornerRadiusOverride(static_cast<const RoundCorner*>(element),
                                          runtime->radius());
      }
    } else if (element->nodeType() == NodeType::Repeater) {
      auto runtime = binding->get<tgfx::Repeater>(element);
      if (runtime != nullptr) {
        resolver->setRepeaterCopiesOverride(static_cast<const Repeater*>(element),
                                            runtime->copies());
      }
    } else if (element->nodeType() == NodeType::Group ||
               element->nodeType() == NodeType::TextBox) {
      ApplyRuntimeModifierOverrides(binding, static_cast<const Group*>(element)->elements,
                                    resolver);
    }
  }
}

static Point SourceTextOrigin(const SourceDrawContext* context, const Text* text) {
  Point origin = text == nullptr ? Point{} : text->renderPosition();
  if (context == nullptr || context->binding == nullptr || text == nullptr) {
    return origin;
  }
  KeyValue xValue;
  KeyValue yValue;
  if (context->binding->read(text, "x", &xValue) &&
      context->binding->read(text, "y", &yValue)) {
    const auto* x = std::get_if<float>(&xValue);
    const auto* y = std::get_if<float>(&yValue);
    if (x != nullptr && y != nullptr && std::isfinite(*x) && std::isfinite(*y)) {
      origin.x = *x;
      origin.y = *y;
    }
  }
  return origin;
}

static bool RuntimeSolidColor(const tgfx::ColorSource* source, tgfx::Color* color) {
  if (source == nullptr || color == nullptr) {
    return false;
  }
  const auto* solid = dynamic_cast<const tgfx::SolidColor*>(source);
  if (solid == nullptr) {
    return false;
  }
  *color = solid->color();
  return true;
}

static bool WriteSourceDrawRecord(SourceDrawContext* context, const tgfx::Path& geometry,
                                  const tgfx::Matrix& matrix, const Element* source,
                                  const Element* painter, const Fill* fill, const Stroke* stroke,
                                  bool stroked, float alpha, size_t glyphOrdinal,
                                  const SourceGlyphRef* glyphRef = nullptr) {
  if (context == nullptr || context->json == nullptr || context->layerContents == nullptr) {
    return false;
  }
  if (geometry.isEmpty() && glyphRef == nullptr) {
    return true;
  }
  std::shared_ptr<tgfx::FillStyle> fillStyle = nullptr;
  std::shared_ptr<tgfx::StrokeStyle> strokeStyle = nullptr;
  if (context->binding != nullptr) {
    if (stroked && stroke != nullptr) {
      strokeStyle = context->binding->get<tgfx::StrokeStyle>(stroke);
    } else if (!stroked && fill != nullptr) {
      fillStyle = context->binding->get<tgfx::FillStyle>(fill);
    }
  }
  bool solid = false;
  Color color = {};
  float painterAlpha = 0.0f;
  float strokeWidth = stroked && stroke != nullptr ? stroke->width : 0.0f;
  if (stroked && stroke != nullptr) {
    const ColorSource* colorSource = stroke->color;
    const bool templateSolid =
        colorSource != nullptr && colorSource->nodeType() == NodeType::SolidColor;
    if (strokeStyle != nullptr) {
      painterAlpha = strokeStyle->alpha();
      strokeWidth = strokeStyle->strokeWidth();
      tgfx::Color runtimeColor = {};
      if (templateSolid && RuntimeSolidColor(strokeStyle->colorSource().get(), &runtimeColor)) {
        solid = true;
        color.red = runtimeColor.red;
        color.green = runtimeColor.green;
        color.blue = runtimeColor.blue;
        color.alpha = runtimeColor.alpha;
      }
    } else {
      painterAlpha = stroke->alpha;
    }
    if (!solid && templateSolid) {
      solid = true;
      color = static_cast<const SolidColor*>(colorSource)->color;
    }
  } else if (!stroked && fill != nullptr) {
    const ColorSource* colorSource = fill->color;
    const bool templateSolid =
        colorSource != nullptr && colorSource->nodeType() == NodeType::SolidColor;
    if (fillStyle != nullptr) {
      painterAlpha = fillStyle->alpha();
      tgfx::Color runtimeColor = {};
      if (templateSolid && RuntimeSolidColor(fillStyle->colorSource().get(), &runtimeColor)) {
        solid = true;
        color.red = runtimeColor.red;
        color.green = runtimeColor.green;
        color.blue = runtimeColor.blue;
        color.alpha = runtimeColor.alpha;
      }
    } else {
      painterAlpha = fill->alpha;
    }
    if (!solid && templateSolid) {
      solid = true;
      color = static_cast<const SolidColor*>(colorSource)->color;
    }
  }
  const float effectiveAlpha = alpha * painterAlpha;
  if (effectiveAlpha <= 0.0f) {
    return true;
  }
  tgfx::Path ink = geometry;
  if (stroked && stroke != nullptr && strokeWidth > 0.0f) {
    tgfx::Stroke strokeGeometry = {};
    strokeGeometry.width = strokeWidth;
    if (strokeStyle != nullptr) {
      strokeGeometry.cap = strokeStyle->lineCap();
      strokeGeometry.join = strokeStyle->lineJoin();
      strokeGeometry.miterLimit = strokeStyle->miterLimit();
    } else {
      strokeGeometry.cap = ToTGFX(stroke->cap);
      strokeGeometry.join = ToTGFX(stroke->join);
      strokeGeometry.miterLimit = stroke->miterLimit;
    }
    tgfx::Path expanded = ink;
    if (strokeGeometry.applyToPath(&expanded, matrix.getMaxScale())) {
      ink = expanded;
    }
  }
  std::string sourcePath = SourceElementPath(*context->layerContents, source, "");
  std::string painterPath = SourceElementPath(*context->layerContents, painter, "");
  if (sourcePath.empty()) {
    return true;
  }
  if (painterPath.empty()) {
    painterPath = sourcePath;
  }
  std::string identity = context->layerPath + "/source" + sourcePath + "/painter" + painterPath;
  identity += "/origin" + sourcePath;
  for (const auto& copy : context->copies) {
    std::string repeatPath = SourceElementPath(*context->layerContents, copy.repeater, "");
    if (!repeatPath.empty()) {
      identity += "/repeat" + repeatPath + "/copy[" + std::to_string(copy.copyIndex) + "]";
    }
  }
  std::string identityPrefix = identity;
  const size_t identityGlyph = glyphRef == nullptr ? glyphOrdinal : glyphRef->glyphOrdinal;
  identity += "/glyph[" + std::to_string(identityGlyph) + "]/base";
  std::string pathData = {};
  std::string inkData = {};
  if (!TGFXPathToSVGString(geometry, &pathData, 200000, 0.01f) ||
      !TGFXPathToSVGString(ink, &inkData, 200000, 0.01f)) {
    return false;
  }
  auto* json = context->json;
  if (!context->first) {
    json->append(",");
  }
  context->first = false;
  json->append("{\"id\":");
  json->string(identity);
  json->append(",\"kind\":");
  json->string(glyphRef == nullptr ? "geometry" : "glyph");
  json->append(",\"instancePath\":");
  json->string(context->instancePath);
  json->append(",\"layerPath\":");
  json->string(context->layerPath);
  json->append(",\"sourceNodeId\":");
  if (source == nullptr) {
    json->append("null");
  } else {
    json->string(source->id);
  }
  json->append(",\"painterNodeId\":");
  if (painter == nullptr) {
    json->append("null");
  } else {
    json->string(painter->id);
  }
  json->append(",\"role\":\"base\",\"geometryOrdinal\":0,\"copyOrdinal\":");
  json->integer(static_cast<int64_t>(context->layerCopyOrdinal));
  json->append(",\"pathData\":");
  json->string(pathData);
  json->append(",\"inkPathData\":");
  json->string(inkData);
  json->append(",\"pathErrorBound\":");
  json->number(std::min(0.25, 0.01 * static_cast<double>(matrix.getMaxScale())));
  json->append(",\"matrix\":");
  json->matrix(matrix);
  json->append(",\"bounds\":");
  json->rect(matrix.mapRect(geometry.getBounds()));
  json->append(",\"inkBounds\":");
  json->rect(matrix.mapRect(ink.getBounds()));
  json->append(",\"fillRule\":");
  json->string(!stroked && fill != nullptr && fill->fillRule == FillRule::EvenOdd ? "evenodd"
                                                                                  : "nonzero");
  json->append(",\"fillRGBA\":");
  if (!stroked && solid) {
    const float components[] = {color.red, color.green, color.blue, color.alpha * effectiveAlpha};
    json->append("[");
    for (size_t index = 0; index < 4; ++index) {
      if (!std::isfinite(components[index])) {
        return false;
      }
      if (index > 0) {
        json->append(",");
      }
      json->number(std::round(std::clamp(components[index], 0.0f, 1.0f) * 255.0f));
    }
    json->append("]");
  } else {
    json->append("null");
  }
  json->append(",\"strokeRGBA\":");
  if (stroked && solid) {
    const float components[] = {color.red, color.green, color.blue, color.alpha * effectiveAlpha};
    json->append("[");
    for (size_t index = 0; index < 4; ++index) {
      if (!std::isfinite(components[index])) {
        return false;
      }
      if (index > 0) {
        json->append(",");
      }
      json->number(std::round(std::clamp(components[index], 0.0f, 1.0f) * 255.0f));
    }
    json->append("]");
  } else {
    json->append("null");
  }
  json->append(",\"strokeWidth\":");
  if (stroked && stroke != nullptr) {
    json->number(strokeWidth);
  } else {
    json->append("null");
  }
  json->append(",\"dependentPaint\":");
  json->append(context->layerDependent || !solid ? "true" : "false");
  json->append(",\"copyIndices\":[");
  for (size_t index = 0; index < context->copies.size(); ++index) {
    if (index > 0) {
      json->append(",");
    }
    json->integer(static_cast<int64_t>(context->copies[index].copyIndex));
  }
  json->append("]");
  if (glyphRef != nullptr) {
    std::string fontResourceId = glyphRef->typeface != nullptr
                                     ? SourceFontResourceId(context, glyphRef->typeface)
                                     : SourceFontResourceId(context, glyphRef->font);
    if (fontResourceId.empty() || glyphRef->glyphId == 0 || glyphRef->runGlyphCount == 0 ||
        glyphRef->runIndex >= glyphRef->runGlyphCount) {
      return false;
    }
    json->append(",\"fontResourceId\":");
    json->string(fontResourceId);
    json->append(",\"fontSize\":");
    json->number(glyphRef->fontSize);
    json->append(",\"glyphId\":");
    json->integer(static_cast<int64_t>(glyphRef->glyphId));
    json->append(",\"glyphOrdinal\":");
    json->integer(static_cast<int64_t>(glyphRef->glyphOrdinal));
    json->append(",\"runId\":");
    json->string(identityPrefix + "/glyph[" + std::to_string(glyphRef->runBase) + "]/base");
    json->append(",\"runIndex\":");
    json->integer(static_cast<int64_t>(glyphRef->runIndex));
    json->append(",\"runGlyphCount\":");
    json->integer(static_cast<int64_t>(glyphRef->runGlyphCount));
  }
  json->append("}");
  return json->ok();
}

static bool WriteSourceTextGlyphDraws(SourceDrawContext* context, const tgfx::Path& path,
                                      const tgfx::Matrix& matrix, const Element* source,
                                      const Fill* fill, const Stroke* stroke, size_t glyphOrdinal,
                                      const SourceGlyphRef* glyphRef) {
  if (fill != nullptr &&
      !WriteSourceDrawRecord(context, path, matrix, source, static_cast<const Element*>(fill), fill,
                             nullptr, false, context->layerAlpha, glyphOrdinal, glyphRef)) {
    return false;
  }
  if (stroke != nullptr &&
      !WriteSourceDrawRecord(context, path, matrix, source, static_cast<const Element*>(stroke),
                             nullptr, stroke, true, context->layerAlpha, glyphOrdinal, glyphRef)) {
    return false;
  }
  return true;
}

static bool SourceIsWhitespaceOnlyText(const std::string& text) {
  for (char value : text) {
    if (value != ' ' && value != '\t' && value != '\r' && value != '\n') {
      return false;
    }
  }
  return true;
}

static bool WriteSourceGeometryEntry(SourceDrawContext* context, const SourceGeometryEntry& entry,
                                     const Fill* fill, const Stroke* stroke) {
  const Element* element = entry.element;
  if (element == nullptr) {
    return true;
  }
  const Element* source = entry.source;
  tgfx::Matrix elementMatrix = context->layerMatrix * ToTGFX(entry.transform);
  if (element->nodeType() == NodeType::Text) {
    const auto* text = static_cast<const Text*>(element);
    if (text->glyphRuns.empty()) {
      if (text->text.empty() || SourceIsWhitespaceOnlyText(text->text)) {
        return true;
      }
      const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
      if (layoutRuns == nullptr || layoutRuns->empty()) {
        return true;
      }
      auto origin = SourceTextOrigin(context, text);
      size_t globalGlyph = 0;
      for (const auto& run : *layoutRuns) {
        size_t runBase = globalGlyph;
        size_t runCount = run.glyphs.size();
        bool hasXforms = !run.xforms.empty();
        auto typeface = run.font.getTypeface();
        for (size_t index = 0; index < runCount; ++index) {
          auto glyphId = run.glyphs[index];
          if (glyphId == 0) {
            continue;
          }
          tgfx::Path glyphPath = {};
          if (typeface == nullptr || !run.font.getPath(glyphId, &glyphPath)) {
            continue;
          }
          Matrix placement = {};
          if (hasXforms && index < run.xforms.size()) {
            const auto& xform = run.xforms[index];
            placement.a = xform.scos;
            placement.b = xform.ssin;
            placement.c = -xform.ssin;
            placement.d = xform.scos;
            placement.tx = xform.tx;
            placement.ty = xform.ty;
          } else if (index < run.positions.size()) {
            placement = Matrix::Translate(run.positions[index].x, run.positions[index].y);
          } else {
            continue;
          }
          placement = Matrix::Translate(origin.x, origin.y) * placement;
          size_t glyphOrdinal = globalGlyph + index;
          SourceGlyphRef ref = {};
          ref.typeface = typeface;
          ref.glyphId = glyphId;
          ref.glyphOrdinal = glyphOrdinal;
          ref.runBase = runBase;
          ref.runIndex = index;
          ref.runGlyphCount = runCount;
          ref.fontSize = run.font.getSize();
          tgfx::Matrix glyphMatrix = elementMatrix * ToTGFX(placement);
          if (!WriteSourceTextGlyphDraws(context, glyphPath, glyphMatrix, source, fill, stroke,
                                         glyphOrdinal, &ref)) {
            return false;
          }
        }
        globalGlyph += runCount;
      }
      return true;
    }
    auto origin = SourceTextOrigin(context, text);
    auto items = ComputeGlyphDrawItems(*text, origin.x, origin.y, {});
    std::vector<SourceGlyphRef> glyphRefs = {};
    size_t globalGlyph = 0;
    for (const auto* run : text->glyphRuns) {
      size_t runBase = globalGlyph;
      size_t runCount = run == nullptr ? 0 : run->glyphs.size();
      for (size_t index = 0; index < runCount; ++index) {
        SourceGlyphRef ref = {};
        ref.font = run->font;
        ref.glyphId = run->glyphs[index];
        ref.glyphOrdinal = globalGlyph + index;
        ref.runBase = runBase;
        ref.runIndex = index;
        ref.runGlyphCount = runCount;
        ref.fontSize = run->fontSize;
        glyphRefs.push_back(ref);
      }
      globalGlyph += runCount;
    }
    for (const auto& item : items) {
      if (item.pathData == nullptr || item.pathData->isEmpty()) {
        continue;
      }
      const SourceGlyphRef* glyphRef =
          item.glyphIndex < glyphRefs.size() ? &glyphRefs[item.glyphIndex] : nullptr;
      tgfx::Path path = ToTGFX(*item.pathData);
      path.transform(ToTGFX(item.transform));
      if (!WriteSourceTextGlyphDraws(context, path, elementMatrix, source, fill, stroke,
                                     item.glyphIndex, glyphRef)) {
        return false;
      }
    }
    return true;
  }
  const auto& overrides =
      context->shapeOverrides == nullptr ? kEmptyShapeOverrides : *context->shapeOverrides;
  tgfx::Path path = {};
  if (!SourceElementTGFXPath(element, overrides, &path) || path.isEmpty()) {
    return true;
  }
  if (fill != nullptr && !WriteSourceDrawRecord(context, path, elementMatrix, source,
                                                static_cast<const Element*>(fill), fill, nullptr,
                                                false, context->layerAlpha, 0)) {
    return false;
  }
  if (stroke != nullptr && !WriteSourceDrawRecord(context, path, elementMatrix, source,
                                                  static_cast<const Element*>(stroke), nullptr,
                                                  stroke, true, context->layerAlpha, 0)) {
    return false;
  }
  return true;
}

static bool WriteSourceScope(SourceDrawContext* context, const std::vector<Element*>& elements,
                             ModifierResolver* resolver, const Matrix& transform,
                             std::vector<SourceGeometryEntry>* accumulator, size_t scopeStart) {
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::Fill || type == NodeType::Stroke) {
      const Fill* fill = type == NodeType::Fill ? static_cast<const Fill*>(element) : nullptr;
      const Stroke* stroke =
          type == NodeType::Stroke ? static_cast<const Stroke*>(element) : nullptr;
      for (size_t index = scopeStart; index < accumulator->size(); ++index) {
        if (!WriteSourceGeometryEntry(context, (*accumulator)[index], fill, stroke)) {
          return false;
        }
      }
      continue;
    }
    if (type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path ||
        type == NodeType::Text) {
      SourceGeometryEntry entry = {};
      entry.element = element;
      if (resolver != nullptr) {
        entry.source = resolver->sourceOf(element);
        auto sources = resolver->sourcesOf(element);
        if (entry.source == nullptr && sources.size() == 1) {
          entry.source = sources.front();
        }
      }
      if (entry.source == nullptr) {
        entry.source = element;
      }
      entry.transform = transform;
      accumulator->push_back(entry);
      continue;
    }
    if (type == NodeType::Group || type == NodeType::TextBox) {
      const auto* group = static_cast<const Group*>(element);
      const Repeater* copyRepeater = nullptr;
      size_t copyIndex = 0;
      bool isCopy =
          resolver != nullptr && resolver->repeaterCopyOf(element, &copyRepeater, &copyIndex);
      if (isCopy) {
        context->copies.push_back({copyRepeater, copyIndex});
      }
      Matrix groupMatrix = transform * BuildGroupMatrix(group);
      if (!WriteSourceScope(context, group->elements, resolver, groupMatrix, accumulator,
                            accumulator->size())) {
        return false;
      }
      if (isCopy) {
        context->copies.pop_back();
      }
    }
  }
  return true;
}

static const RuntimeBinding* SourceLayerBinding(const SourceDrawContext* context,
                                                const ReferenceLayerInstance* instance) {
  if (context == nullptr || context->frame == nullptr || instance == nullptr ||
      instance->instanceIndex >= context->frame->instances.size()) {
    return nullptr;
  }
  const auto* frameInstance = context->frame->instances[instance->instanceIndex].get();
  return frameInstance == nullptr ? nullptr : &frameInstance->actors.binding;
}

static bool WriteSourceLayer(SourceDrawContext* context, const Layer* layer,
                             const std::string& instancePath, const std::string& layerPath,
                             const tgfx::Matrix& parentMatrix, float parentAlpha,
                             bool parentVisible, bool parentDependent, size_t depth) {
  if (layer == nullptr || depth > 256) {
    return true;
  }
  const ReferenceLayerInstance* instance =
      context->frame == nullptr ? nullptr : context->frame->LookupLayer(layerPath);
  const RuntimeBinding* layerBinding = SourceLayerBinding(context, instance);
  float layerAlpha = layer->alpha;
  bool layerVisible = layer->visible;
  tgfx::Matrix layerMatrix = parentMatrix * ToTGFX(BuildLayerMatrix(layer));
  if (instance != nullptr && instance->runtimeLayer != nullptr) {
    layerAlpha = instance->runtimeLayer->alpha();
    layerVisible = instance->runtimeLayer->visible();
    if (context->frame->root != nullptr) {
      layerMatrix = instance->runtimeLayer->getRelativeMatrix(context->frame->root.get());
    }
  }
  bool visible = parentVisible && layerVisible;
  float alpha = parentAlpha * layerAlpha;
  if (!std::isfinite(alpha)) {
    return false;
  }
  bool dependent = parentDependent || !layer->filters.empty() || !layer->styles.empty() ||
                   layer->mask != nullptr || layer->blendMode != BlendMode::Normal ||
                   layer->hasScrollRect;
  if (visible && alpha > 0.0f && layer->composition == nullptr && !layer->contents.empty()) {
    ModifierResolver resolver(context->document, 200000);
    std::vector<ShapeGeometryOverride> shapeOverrides = {};
    if (layerBinding != nullptr) {
      ApplyRuntimeModifierOverrides(layerBinding, layer->contents, &resolver);
      CollectRuntimeShapeOverrides(layerBinding, layer->contents, &shapeOverrides);
    }
    auto resolved = resolver.resolveWithOverrides(layer->contents, shapeOverrides);
    resolver.clearModifierOverrides();
    if (resolver.status() != ResolveStatus::Failed) {
      auto* previousContents = context->layerContents;
      auto* previousOverrides = context->shapeOverrides;
      const auto* previousBinding = context->binding;
      auto previousInstancePath = context->instancePath;
      auto previousLayerPath = context->layerPath;
      auto previousMatrix = context->layerMatrix;
      auto previousAlpha = context->layerAlpha;
      auto previousDependent = context->layerDependent;
      auto previousCopies = context->copies;
      context->binding = layerBinding;
      context->layerContents = &layer->contents;
      context->shapeOverrides = &shapeOverrides;
      context->instancePath = instancePath;
      context->layerPath = layerPath;
      context->layerMatrix = layerMatrix;
      context->layerAlpha = alpha;
      context->layerDependent = dependent;
      context->copies.clear();
      std::vector<SourceGeometryEntry> accumulator = {};
      if (!WriteSourceScope(context, resolved, &resolver, Matrix{}, &accumulator, 0)) {
        return false;
      }
      context->binding = previousBinding;
      context->layerContents = previousContents;
      context->shapeOverrides = previousOverrides;
      context->instancePath = previousInstancePath;
      context->layerPath = previousLayerPath;
      context->layerMatrix = previousMatrix;
      context->layerAlpha = previousAlpha;
      context->layerDependent = previousDependent;
      context->copies = std::move(previousCopies);
    }
  }
  if (layer->composition != nullptr) {
    std::string scopePath = layerPath + "/composition";
    for (size_t index = 0; index < layer->composition->layers.size(); ++index) {
      const auto* compLayer = layer->composition->layers[index];
      std::string compPath = scopePath + "/layer[" + std::to_string(index) + "]";
      if (!WriteSourceLayer(context, compLayer, scopePath, compPath, layerMatrix, alpha, visible,
                            dependent, depth + 1)) {
        return false;
      }
    }
  }
  for (size_t index = 0; index < layer->children.size(); ++index) {
    const auto* child = layer->children[index];
    std::string childPath = layerPath + "/layer[" + std::to_string(index) + "]";
    if (!WriteSourceLayer(context, child, instancePath, childPath, layerMatrix, alpha, visible,
                          dependent, depth + 1)) {
      return false;
    }
  }
  return true;
}

static bool ReadFontBytesFromPath(const std::string& path, size_t maximumBytes,
                                  std::vector<uint8_t>* bytes) {
  if (path.empty() || bytes == nullptr) {
    return false;
  }
  std::ifstream input(path, std::ios::binary);
  if (!input.is_open()) {
    return false;
  }
  input.seekg(0, std::ios::end);
  std::streamoff end = static_cast<std::streamoff>(input.tellg());
  if (end <= 0) {
    return false;
  }
  auto length = static_cast<uint64_t>(end);
  if (length > maximumBytes) {
    return false;
  }
  input.seekg(0, std::ios::beg);
  bytes->resize(static_cast<size_t>(length));
  return static_cast<bool>(
      input.read(reinterpret_cast<char*>(bytes->data()), static_cast<std::streamsize>(length)));
}

static bool WriteSourceFonts(SourceJSONWriter* json, const SourceDrawContext& context,
                             const std::shared_ptr<SVGExportBudget>& budget) {
  if (json == nullptr) {
    return false;
  }
  json->append("[");
  for (size_t index = 0; index < context.fonts.size(); ++index) {
    const auto& resource = context.fonts[index];
    if (index > 0) {
      json->append(",");
    }
    json->append("{\"id\":");
    json->string(resource.id);
    json->append(",\"kind\":\"font\"");
    if (resource.typeface != nullptr) {
      const auto family = resource.typeface->fontFamily();
      const auto style = resource.typeface->fontStyle();
      json->append(",\"family\":");
      json->string(family);
      json->append(",\"style\":");
      json->string(style);
      json->append(",\"unitsPerEm\":");
      json->integer(resource.typeface->unitsPerEm());
      std::vector<uint8_t> data = {};
      size_t maxBytes = budget == nullptr ? 0 : budget->limits.maxOutputBytes / 2;
      if (budget != nullptr) {
        auto remaining = budget->remaining(SVGBudgetKind::EncodedBytes);
        if (remaining < maxBytes) {
          maxBytes = remaining;
        }
      }
      auto stream = resource.typeface->openStream();
      if (stream != nullptr && stream->size() > 0 && stream->size() <= maxBytes) {
        data.resize(stream->size());
        if (stream->read(data.data(), data.size()) != data.size()) {
          return false;
        }
      } else {
        std::string fontPath = {};
        if (context.options != nullptr) {
          for (const auto& fontFile : context.options->fontFiles) {
            auto fileTypeface = tgfx::Typeface::MakeFromPath(fontFile, 0);
            if (fileTypeface != nullptr && fileTypeface->fontFamily() == family &&
                fileTypeface->fontStyle() == style) {
              fontPath = fontFile;
              break;
            }
          }
        }
        if (fontPath.empty()) {
          auto location = SystemFonts::FindFont(family, style);
          if (location.path.empty()) {
            location = SystemFonts::FindFont(family, "");
          }
          fontPath = location.path;
        }
        if (!fontPath.empty() && !ReadFontBytesFromPath(fontPath, maxBytes, &data)) {
          data.clear();
        }
      }
      if (!data.empty()) {
        if (budget != nullptr && !budget->consume(SVGBudgetKind::EncodedBytes, data.size())) {
          return false;
        }
        json->append(",\"bytes\":");
        json->integer(static_cast<int64_t>(data.size()));
        json->append(",\"dataUri\":");
        json->string("data:application/octet-stream;base64," +
                     Base64Encode(data.data(), data.size()));
      } else {
        json->append(",\"fingerprintSource\":\"owned-glyph-outlines\"");
      }
    } else {
      json->append(",\"family\":");
      json->string("");
      json->append(",\"style\":");
      json->string("");
      json->append(",\"unitsPerEm\":");
      json->integer(resource.font == nullptr ? 0 : resource.font->unitsPerEm);
      json->append(",\"fingerprintSource\":\"owned-glyph-outlines\"");
    }
    json->append("}");
  }
  json->append("]");
  return json->ok();
}

static bool SerializeSourceFrame(const PAGXDocument& document, const RenderOptions& options,
                                 const ReferenceScene& scene, const ReferenceSceneFrame& frame,
                                 const std::shared_ptr<SVGExportBudget>& budget,
                                 tgfx::Context* /*context*/, std::string* result) {
  SourceJSONWriter json(budget->limits.maxOutputBytes);
  json.append("{\"version\":1,\"origin\":\"actual-source-frame-oracle\",\"stateSource\":");
  json.string(options.svgNoAnimation ? "template-static" : "selected-runtime");
  json.append(",\"mode\":");
  json.string(options.svgNoAnimation ? "static" : "animated");
  json.append(",\"rootSelection\":");
  json.string(SVGRootSelectionName(options));
  json.append(",\"animationId\":");
  if (options.svgAnimation.selection == SVGAnimationSelection::Named) {
    json.string(options.svgAnimation.animationId);
  } else {
    json.append("null");
  }
  json.append(",\"timeUs\":");
  json.integer(frame.elapsedUs);
  json.append(",\"canvas\":{\"width\":");
  json.number(document.width);
  json.append(",\"height\":");
  json.number(document.height);
  json.append(",\"scale\":");
  json.number(options.scale);
  json.append(",\"backgroundRGBA\":[");
  const float background[] = {options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha};
  for (size_t index = 0; index < 4; ++index) {
    if (index > 0) json.append(",");
    json.number(options.hasBackground ? std::round(background[index] * 255) : 0);
  }
  json.append("],\"colorSpace\":\"srgb\"},\"fonts\":[");
  for (size_t index = 0; index < options.fontFiles.size(); index++) {
    if (index > 0) json.append(",");
    json.string(options.fontFiles[index]);
  }
  json.append("],\"clocks\":");
  if (!WriteSourceClocks(&json, scene, frame.elapsedUs)) {
    std::cerr << "pagx render: failed to serialize independent source clocks\n";
    return false;
  }
  json.append(",\"draws\":[");
  SourceDrawContext context = {};
  context.json = &json;
  context.document = &document;
  context.frame = &frame;
  context.options = &options;
  context.canvas = Rect::MakeXYWH(0, 0, document.width, document.height);
  context.budget = budget;
  for (size_t index = 0; index < document.layers.size(); ++index) {
    const auto* layer = document.layers[index];
    if (layer == nullptr) {
      continue;
    }
    std::string layerPath = "root/layer[" + std::to_string(index) + "]";
    if (!WriteSourceLayer(&context, layer, "root", layerPath, tgfx::Matrix::I(), 1.0f, true, false,
                          0)) {
      std::cerr << "pagx render: failed to serialize the independent source draw tree\n";
      return false;
    }
  }
  json.append("],\"resources\":");
  if (!WriteSourceFonts(&json, context, budget)) {
    auto reason = budget->failureReason();
    std::cerr << "pagx render: failed to serialize independent source font resources (budget="
              << (reason.empty() ? "none" : reason) << ")\n";
    return false;
  }
  json.append(",\"rasterEvidence\":{\"complete\":");
  json.append(options.svgSourceMetadataOnly ? "false" : "true");
  json.append(",\"imageOutput\":");
  json.string(options.outputFile);
  json.append(",\"region\":");
  json.rect(ToTGFX(context.canvas));
  json.append("}}\n");
  if (!json.ok()) {
    auto reason = budget->failureReason();
    std::cerr << "pagx render: independent source witness exceeds its output budget (budget="
              << (reason.empty() ? "none" : reason) << ")\n";
    return false;
  }
  *result = json.result();
  return true;
}

static tgfx::Bitmap RenderSVGReference(const std::shared_ptr<PAGXDocument>& document,
                                       const RenderOptions& options, FontConfig* effectiveFonts,
                                       const std::shared_ptr<SVGExportBudget>& budget,
                                       bool* metadataWritten) {
  ReferenceFrameOptions referenceOptions = {};
  referenceOptions.exportAnimation = !options.svgNoAnimation;
  referenceOptions.selection = options.svgAnimation.selection == SVGAnimationSelection::Named
                                   ? ReferenceAnimationSelection::Named
                                   : (options.svgAnimation.selection == SVGAnimationSelection::All
                                          ? ReferenceAnimationSelection::All
                                          : ReferenceAnimationSelection::Default);
  referenceOptions.animationId = options.svgAnimation.animationId;
  referenceOptions.fontConfig = effectiveFonts;
  referenceOptions.budget = budget;
  std::string referenceFailure = {};
  auto scene = ReferenceScene::Make(document.get(), referenceOptions, &referenceFailure);
  if (scene == nullptr) {
    std::cerr << "pagx render: failed to build SVG reference actors";
    if (!referenceFailure.empty()) {
      std::cerr << ": " << referenceFailure;
    }
    std::cerr << '\n';
    return {};
  }
  auto timeUs = options.hasTime ? static_cast<int64_t>(std::llround(options.timeSeconds * 1e6)) : 0;
  auto frame = scene->PrepareFrame(timeUs);
  if (frame == nullptr || frame->root == nullptr) {
    std::cerr << "pagx render: failed to evaluate SVG reference frame";
    if (!scene->failureReason().empty()) {
      std::cerr << ": " << scene->failureReason();
    }
    std::cerr << '\n';
    return {};
  }
  if (options.svgSourceMetadataOnly) {
    std::string sourceWitness = {};
    if (!SerializeSourceFrame(*document, options, *scene, *frame, budget, nullptr,
                              &sourceWitness)) {
      std::cerr << "pagx render: failed to serialize independent source witness\n";
      return {};
    }
    *metadataWritten = WriteStringToFile(sourceWitness, options.svgSourceWitness, "pagx render");
    return {};
  }
  double width = std::ceil(static_cast<double>(document->width) * options.scale);
  double height = std::ceil(static_cast<double>(document->height) * options.scale);
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
      width > budget->limits.maxRasterEdge || height > budget->limits.maxRasterEdge) {
    std::cerr << "pagx render: SVG reference canvas exceeds the pixel budget\n";
    return {};
  }
  auto outputWidth = static_cast<int>(width);
  auto outputHeight = static_cast<int>(height);
  if (!budget->consume(SVGBudgetKind::RasterPixels,
                       static_cast<size_t>(outputWidth) * static_cast<size_t>(outputHeight))) {
    std::cerr << "pagx render: " << budget->failureReason() << '\n';
    return {};
  }
  pag::DeviceLockScope lock = {};
  if (!lock) {
    std::cerr << "pagx render: failed to acquire SVG reference device\n";
    return {};
  }
  auto* context = lock.context();
  auto surface = tgfx::Surface::Make(context, outputWidth, outputHeight);
  if (surface == nullptr) {
    std::cerr << "pagx render: failed to create SVG reference surface\n";
    return {};
  }
  tgfx::DisplayList displayList = {};
  displayList.setRenderMode(tgfx::RenderMode::Direct);
  displayList.root()->addChild(frame->root);
  displayList.setZoomScale(options.scale);
  if (options.hasBackground) {
    displayList.setBackgroundColor(
        tgfx::Color(options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha));
  }
  displayList.render(surface.get(), false);
  tgfx::Bitmap bitmap(outputWidth, outputHeight, false, false);
  if (bitmap.isEmpty()) {
    std::cerr << "pagx render: failed to allocate the SVG reference bitmap\n";
    return {};
  }
  tgfx::Pixmap pixels(bitmap);
  if (!surface->readPixels(pixels.info(), pixels.writablePixels())) {
    std::cerr << "pagx render: failed to read SVG reference pixels\n";
    return {};
  }
  if (!options.svgSourceWitness.empty()) {
    std::string sourceWitness = {};
    if (!SerializeSourceFrame(*document, options, *scene, *frame, budget, context,
                              &sourceWitness)) {
      return {};
    }
    if (!WriteStringToFile(sourceWitness, options.svgSourceWitness, "pagx render")) {
      std::cerr << "pagx render: failed to write the independent source witness\n";
      return {};
    }
  }
  std::string backend = "unknown";
  switch (context->backend()) {
    case tgfx::Backend::OpenGL: {
      const auto* info = context->gpu()->info();
      backend = info != nullptr && info->renderer.find("SwiftShader") != std::string::npos
                    ? "opengl-swiftshader"
                    : "opengl";
      break;
    }
    case tgfx::Backend::Metal:
      backend = "metal";
      break;
    default:
      break;
  }
  const char* selection = options.svgAnimation.selection == SVGAnimationSelection::Named ? "named"
                          : options.svgAnimation.selection == SVGAnimationSelection::All
                              ? "all"
                              : "default";
  std::cout << "svg-reference: {\"backend\":\"" << backend << "\",\"mode\":\""
            << (options.hasTime ? "animated" : "static") << "\",\"rootSelection\":\"" << selection
            << "\",\"time\":";
  if (options.hasTime) {
    char timeBuffer[32] = {};
    snprintf(timeBuffer, sizeof(timeBuffer), "%.17g", options.timeSeconds);
    std::cout << timeBuffer;
  } else {
    std::cout << "null";
  }
  std::cout << ",\"timeUs\":" << timeUs << ",\"animationId\":";
  if (options.svgAnimation.selection == SVGAnimationSelection::Named &&
      !options.svgAnimation.animationId.empty()) {
    std::cout << "\"" << EscapeJson(options.svgAnimation.animationId) << "\"";
  } else {
    std::cout << "null";
  }
  std::cout << ",\"fonts\":[";
  for (size_t i = 0; i < options.fontFiles.size(); i++) {
    if (i > 0) {
      std::cout << ",";
    }
    std::cout << "\"" << EscapeJson(options.fontFiles[i]) << "\"";
  }
  std::cout << "],\"instances\":" << frame->instances.size()
            << ",\"canvas\":{\"width\":" << document->width << ",\"height\":" << document->height
            << ",\"scale\":" << options.scale << ",\"colorSpace\":\"srgb\"}}\n";
  return bitmap;
}

static tgfx::Bitmap RenderCore(const RenderOptions& options, bool* metadataWritten) {
  auto document = LoadDocument(options.inputFile, "pagx render");
  if (document == nullptr) {
    return {};
  }
  // Start from the document's own font config, matching `pagx export`; replacing it with an empty
  // config discards fonts recorded at import time and makes text layout/reshape fail in the
  // reference render even though the SVG export succeeded.
  FontConfig fontConfig = document->fontConfig();
  if (!LoadFontConfig(&fontConfig, options.fontFiles, options.fallbacks, "pagx render")) {
    return {};
  }
  std::shared_ptr<SVGExportBudget> referenceBudget = nullptr;
  if (options.svgReference) {
    referenceBudget = std::make_shared<SVGExportBudget>(SVGBudget{});
    if (!ValidateReachableInput(document.get(), SVGExportOptions{}, referenceBudget)) {
      std::cerr << "pagx render: " << referenceBudget->failureReason() << '\n';
      return {};
    }
  }
  if (!PrepareDocumentForRendering(document.get(), &fontConfig, "pagx render")) {
    return {};
  }
  if (options.svgReference) {
    return RenderSVGReference(document, options, &fontConfig, referenceBudget, metadataWritten);
  }

  const pagx::Layer* documentTarget = nullptr;
  std::string outputViewError;
  auto outputViewStatus =
      pagx::ResolveOutputView(document.get(), &documentTarget, &outputViewError);
  if (outputViewStatus == pagx::OutputViewStatus::Invalid) {
    std::cerr << "pagx render: error: " << outputViewError << "\n";
    return {};
  }
  if (options.hasTime && outputViewStatus == pagx::OutputViewStatus::Valid) {
    std::cerr << "pagx render: error: --time cannot be combined with a document target view\n";
    return {};
  }

  // Animated frame requested: evaluate the timelines at the requested playback time and render
  // through the runtime scene. PAGScene::Make() reuses the already-applied layout.
  if (options.hasTime) {
    return RenderAnimatedFrame(document, options);
  }

  bool hasExplicitTarget = !options.id.empty() || !options.xpath.empty();
  bool hasTarget = hasExplicitTarget || outputViewStatus == pagx::OutputViewStatus::Valid;
  std::shared_ptr<tgfx::Layer> rootLayer = nullptr;
  std::shared_ptr<tgfx::Layer> targetTgfxLayer = nullptr;
  LayerBuildResult buildResult = {};

  if (hasTarget) {
    buildResult = LayerBuilder::BuildWithMap(document.get());
    rootLayer = buildResult.root;
  } else {
    rootLayer = LayerBuilder::Build(document.get());
  }
  if (rootLayer == nullptr) {
    CommandError("pagx render") << "failed to build layer tree\n";
    return {};
  }

  if (hasTarget) {
    const Layer* targetPagxLayer = nullptr;
    if (!options.id.empty()) {
      auto* node = document->findNode(options.id);
      if (node == nullptr) {
        CommandError("pagx render") << "no node found with id '" << options.id << "'\n";
        return {};
      }
      if (node->nodeType() != NodeType::Layer) {
        CommandError("pagx render") << "node '" << options.id << "' is not a Layer\n";
        return {};
      }
      targetPagxLayer = static_cast<const Layer*>(node);
    } else if (!options.xpath.empty()) {
      xmlDocPtr xmlDoc = xmlReadFile(options.inputFile.c_str(), nullptr, XML_PARSE_NONET);
      if (xmlDoc == nullptr) {
        CommandError("pagx render") << "failed to parse XML from '" << options.inputFile << "'\n";
        return {};
      }
      targetPagxLayer = EvaluateSingleXPath(xmlDoc, options.xpath, document.get(), "render");
      xmlFreeDoc(xmlDoc);
      if (targetPagxLayer == nullptr) {
        CommandError("pagx render") << "no matching Layer found\n";
        return {};
      }
    } else {
      targetPagxLayer = documentTarget;
    }
    targetTgfxLayer = buildResult.getLayer(targetPagxLayer);
    if (targetTgfxLayer == nullptr) {
      CommandError("pagx render") << "target Layer has no rendered layer\n";
      return {};
    }
  }

  float sourceWidth = 0;
  float sourceHeight = 0;
  float offsetX = 0;
  float offsetY = 0;

  tgfx::DisplayList displayList = {};
  displayList.setRenderMode(tgfx::RenderMode::Direct);
  displayList.root()->addChild(rootLayer);

  if (targetTgfxLayer != nullptr) {
    if (hasExplicitTarget || options.hasCrop) {
      auto globalBounds = targetTgfxLayer->getBounds(rootLayer.get(), true);
      if (options.hasCrop) {
        sourceWidth = options.cropWidth;
        sourceHeight = options.cropHeight;
        offsetX = globalBounds.left + options.cropX;
        offsetY = globalBounds.top + options.cropY;
      } else {
        sourceWidth = globalBounds.width();
        sourceHeight = globalBounds.height();
        offsetX = globalBounds.left;
        offsetY = globalBounds.top;
      }
    } else {
      const auto& bounds = *document->outputBounds;
      sourceWidth = bounds.width;
      sourceHeight = bounds.height;
      offsetX = bounds.x;
      offsetY = bounds.y;
    }
  } else {
    sourceWidth = options.hasCrop ? options.cropWidth : document->width;
    sourceHeight = options.hasCrop ? options.cropHeight : document->height;
    if (options.hasCrop) {
      offsetX = -options.cropX;
      offsetY = -options.cropY;
    }
  }

  // Keep float multiplication so decimal scales retain the existing pixel rounding behavior.
  double pixelWidth = std::ceil(sourceWidth * options.scale);
  double pixelHeight = std::ceil(sourceHeight * options.scale);
  constexpr double maxDimension = static_cast<double>(std::numeric_limits<int>::max());
  if (!std::isfinite(pixelWidth) || !std::isfinite(pixelHeight) || pixelWidth < 1.0 ||
      pixelHeight < 1.0 || pixelWidth > maxDimension || pixelHeight > maxDimension) {
    CommandError("pagx render") << "output dimensions are not renderable (" << pixelWidth << "x"
                                << pixelHeight << ")\n";
    return {};
  }
  int outputWidth = static_cast<int>(pixelWidth);
  int outputHeight = static_cast<int>(pixelHeight);

  auto device = pag::Devices::MakeDefault();
  if (device == nullptr) {
    CommandError("pagx render") << "failed to create the GPU device\n";
    return {};
  }
  auto context = pag::Devices::LockContext(device);
  if (context == nullptr) {
    CommandError("pagx render") << "failed to lock the GPU context\n";
    return {};
  }

  if (options.hasBackground) {
    displayList.setBackgroundColor(
        tgfx::Color(options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha));
  }

  auto surface = tgfx::Surface::Make(context, outputWidth, outputHeight);
  if (surface == nullptr) {
    device->unlock();
    CommandError("pagx render") << "failed to create surface (" << outputWidth << "x"
                                << outputHeight << ")\n";
    return {};
  }

  if (targetTgfxLayer != nullptr) {
    auto canvas = surface->getCanvas();
    canvas->clear(displayList.backgroundColor());
    pagx::ApplyOutputViewTransform(
        canvas, pagx::Rect::MakeXYWH(offsetX, offsetY, sourceWidth, sourceHeight), options.scale,
        tgfx::Point());
    if (!pagx::DrawOutputTarget(canvas, rootLayer, targetTgfxLayer)) {
      device->unlock();
      std::cerr << "pagx render: failed to prepare target layer for rendering\n";
      return {};
    }
  } else {
    displayList.setZoomScale(options.scale);
    if (offsetX != 0.0f || offsetY != 0.0f) {
      displayList.setContentOffset(offsetX * options.scale, offsetY * options.scale);
    }
    displayList.render(surface.get());
  }

  tgfx::Bitmap bitmap(outputWidth, outputHeight, false, false);
  if (bitmap.isEmpty()) {
    device->unlock();
    CommandError("pagx render") << "failed to allocate bitmap\n";
    return {};
  }
  tgfx::Pixmap pixmap(bitmap);
  bool readSuccess = surface->readPixels(pixmap.info(), pixmap.writablePixels());
  device->unlock();
  if (!readSuccess) {
    CommandError("pagx render") << "failed to read pixels from surface\n";
    return {};
  }
  return bitmap;
}

#ifdef PAG_BUILD_VIDEO_EXPORTER
// Renders the document's animations as an image sequence into options.framesDir. Frame production
// is delegated to VideoExporter so that the timeline semantics stay identical to the video path.
static int RenderFrameSequence(const RenderOptions& options) {
  auto document =
      LoadVideoDocument(options.inputFile, options.fontFiles, options.fallbacks, "pagx render");
  if (document == nullptr) {
    return 1;
  }

  VideoExportOptions videoOptions = {};
  videoOptions.frameRate = options.frameRate;
  videoOptions.duration = options.duration;
  videoOptions.scale = options.scale;
  if (options.hasBackground) {
    videoOptions.background =
        Color{options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha, ColorSpace::SRGB};
  }
  std::string errorMsg = {};
  auto source = VideoFrameSource::Make(document, videoOptions, &errorMsg);
  if (source == nullptr) {
    CommandError("pagx render") << errorMsg << "\n";
    return 1;
  }
  const auto& exporter = source->exporter();

  std::error_code createError = {};
  std::filesystem::create_directories(options.framesDir, createError);
  if (createError || !std::filesystem::is_directory(options.framesDir)) {
    CommandError("pagx render") << "failed to create directory '" << options.framesDir << "'\n";
    return 1;
  }
  auto isEmpty = std::filesystem::is_empty(options.framesDir, createError);
  if (createError) {
    CommandError("pagx render") << "failed to inspect directory '" << options.framesDir << "'\n";
    return 1;
  }
  if (!isEmpty) {
    CommandError("pagx render") << "frame directory '" << options.framesDir << "' must be empty\n";
    return 1;
  }

  auto width = exporter->width();
  auto height = exporter->height();
  auto frameCount = exporter->frameCount();
  int fileNameWidth = 6;
  for (auto index = frameCount - 1; index >= 10; index /= 10) {
    ++fileNameWidth;
  }
  ImageFrameContext frameContext = {};
  frameContext.width = width;
  frameContext.height = height;
  frameContext.format = GetEncodedFormat(options.format);
  frameContext.quality = options.quality;
  frameContext.framesDir = options.framesDir;
  frameContext.extension = options.format;
  frameContext.fileNameWidth = fileNameWidth;
  if (!RunVideoFrames(*source, "pagx render", "pagx render: error: ", WriteImageFrame,
                      &frameContext, &errorMsg)) {
    for (const auto& file : frameContext.writtenFiles) {
      std::error_code cleanupError = {};
      std::filesystem::remove(file, cleanupError);
    }
    return 1;
  }

  float durationSeconds =
      static_cast<float>(static_cast<double>(frameCount) / exporter->frameRate().framesPerSecond());
  std::cout << "pagx render: wrote " << frameCount << " frames to " << options.framesDir << " ("
            << width << "x" << height << ", " << FormatVideoFrameRate(exporter->frameRate())
            << " fps, " << durationSeconds << "s)\n";
  return 0;
}
#endif

tgfx::Bitmap RenderToBitmap(int argc, char* argv[]) {
  RenderOptions options = {};
  auto parseResult = ParseRenderOptions(argc, argv, &options);
  if (parseResult != 0) {
    return {};
  }
  bool metadataWritten = false;
  return RenderCore(options, &metadataWritten);
}

int RunRender(int argc, char* argv[]) {
  RenderOptions options = {};
  auto parseResult = ParseRenderOptions(argc, argv, &options);
  if (parseResult != 0) {
    return parseResult == -1 ? 0 : parseResult;
  }
#ifdef PAG_BUILD_VIDEO_EXPORTER
  if (!options.framesDir.empty()) {
    return RenderFrameSequence(options);
  }
#else
  if (!options.framesDir.empty()) {
    CommandError("pagx render") << "--frames-dir requires PAG_BUILD_VIDEO_EXPORTER=ON\n";
    return 1;
  }
#endif
  bool metadataWritten = false;
  auto bitmap = RenderCore(options, &metadataWritten);
  if (options.svgSourceMetadataOnly) {
    return metadataWritten ? 0 : 1;
  }
  if (bitmap.isEmpty()) {
    return 1;
  }
  tgfx::Pixmap pixmap(bitmap);
  auto encodedData =
      tgfx::ImageCodec::Encode(pixmap, GetEncodedFormat(options.format), options.quality);
  if (encodedData == nullptr) {
    CommandError("pagx render") << "failed to encode image\n";
    return 1;
  }
  if (!WriteDataToFile(options.outputFile, encodedData)) {
    CommandError("pagx render") << "failed to write '" << options.outputFile << "'\n";
    return 1;
  }
  std::cout << "pagx render: wrote " << options.outputFile << " (" << bitmap.width() << "x"
            << bitmap.height() << ")\n";
  return 0;
}

}  // namespace pagx::cli
