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
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include "cli/CliUtils.h"
#include "cli/XPathQuery.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGTimeline.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Node.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/types/Color.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/LayerBuilder.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Stream.h"
#include "tgfx/gpu/GPU.h"
#include "tgfx/layers/DisplayList.h"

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
      << "  --crop <x,y,w,h>          Crop region in document coordinates\n"
      << "  --id <id>                 Render only the Layer with the specified id\n"
      << "  --xpath <expr>            Render only the Layer matched by XPath expression\n"
      << "  --quality <0-100>         Encoding quality (default: 100)\n"
      << "  --background <color>      Background color (hex: #RRGGBB or #RRGGBBAA)\n"
      << "  --font <path>             Register a font file (can be specified multiple times)\n"
      << "  --fallback <path|name>    Add a fallback font file or system font name (can be\n"
         "                            specified multiple times)\n";
}

static bool ParseHexColor(const std::string& hex, float* red, float* green, float* blue,
                          float* alpha) {
  std::string color = hex;
  if (!color.empty() && color[0] == '#') {
    color = color.substr(1);
  }
  if (color.size() != 6 && color.size() != 8) {
    return false;
  }
  char* endPtr = nullptr;
  unsigned long value = strtoul(color.c_str(), &endPtr, 16);
  if (endPtr != color.c_str() + color.size()) {
    return false;
  }
  if (color.size() == 8) {
    *red = static_cast<float>((value >> 24) & 0xFF) / 255.0f;
    *green = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
    *blue = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
    *alpha = static_cast<float>(value & 0xFF) / 255.0f;
  } else {
    *red = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
    *green = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
    *blue = static_cast<float>(value & 0xFF) / 255.0f;
    *alpha = 1.0f;
  }
  return true;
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
    } else if (arg == "--format" && i + 1 < argc) {
      options->format = argv[++i];
      if (options->format != "png" && options->format != "webp" && options->format != "jpg") {
        std::cerr << "pagx render: unsupported format '" << options->format << "'\n";
        return 1;
      }
    } else if (arg == "--scale" && i + 1 < argc) {
      char* endPtr = nullptr;
      options->scale = strtof(argv[++i], &endPtr);
      if (endPtr == argv[i] || *endPtr != '\0' || !std::isfinite(options->scale) ||
          options->scale <= 0.0f) {
        std::cerr << "pagx render: invalid scale '" << argv[i] << "'\n";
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
        std::cerr << "pagx render: invalid crop format, expected x,y,w,h\n";
        return 1;
      }
    } else if (arg == "--quality" && i + 1 < argc) {
      char* endPtr = nullptr;
      errno = 0;
      long val = strtol(argv[++i], &endPtr, 10);
      if (errno != 0 || endPtr == argv[i] || *endPtr != '\0' || val < 0 || val > 100) {
        std::cerr << "pagx render: invalid quality '" << argv[i] << "', must be 0-100\n";
        return 1;
      }
      options->quality = static_cast<int>(val);
    } else if (arg == "--background" && i + 1 < argc) {
      options->hasBackground = true;
      if (!ParseHexColor(argv[++i], &options->bgRed, &options->bgGreen, &options->bgBlue,
                         &options->bgAlpha)) {
        std::cerr << "pagx render: invalid color format, expected #RRGGBB or #RRGGBBAA\n";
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
      std::cerr << "pagx render: unknown option '" << arg << "'\n";
      return 1;
    } else {
      options->inputFile = arg;
    }
    i++;
  }
  if (!options->id.empty() && !options->xpath.empty()) {
    std::cerr << "pagx render: --id and --xpath are mutually exclusive\n";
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
    std::cerr << "pagx render: --time cannot be combined with --id / --xpath\n";
    return 1;
  }
  if (options->hasTime && options->hasCrop) {
    // The animated render path skips the crop pipeline (it samples the timeline at a single
    // frame and writes the full document bounds), so combining these would silently ignore the
    // crop region. Reject the combination so the user notices instead of getting a full-frame
    // output.
    std::cerr << "pagx render: --time cannot be combined with --crop\n";
    return 1;
  }
  if (options->inputFile.empty()) {
    std::cerr << "pagx render: missing input file\n";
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
  fclose(file);
  return written == data->size();
}

// Renders a single animation frame through the runtime animation path. The document's top-level
// timelines are all seeked to `options.timeSeconds` and applied before drawing, and the timelines
// mounted on Composition slots are advanced by the same amount from a fresh scene, so an animated
// element's alpha / position / color reflect that playback time. Static documents (no animations)
// fall through to a plain draw, which is equivalent to the layer-tree path at the default state.
static tgfx::Bitmap RenderAnimatedFrame(const std::shared_ptr<PAGXDocument>& document,
                                        const RenderOptions& options) {
  auto scene = PAGScene::Make(document);
  if (scene == nullptr) {
    std::cerr << "pagx render: failed to build animation scene\n";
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
    std::cerr << "pagx render: output dimensions are zero\n";
    return {};
  }

  auto surface = PAGSurface::MakeOffscreen(outputWidth, outputHeight);
  if (surface == nullptr) {
    std::cerr << "pagx render: failed to create surface (" << outputWidth << "x" << outputHeight
              << ")\n";
    return {};
  }

  auto* displayOptions = scene->getDisplayOptions();
  displayOptions->setZoomScale(options.scale);
  if (options.hasBackground) {
    displayOptions->setBackgroundColor(
        Color{options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha, ColorSpace::SRGB});
  }

  if (!scene->draw(surface)) {
    std::cerr << "pagx render: failed to draw animation scene\n";
    return {};
  }

  tgfx::Bitmap bitmap(outputWidth, outputHeight, false, false);
  if (bitmap.isEmpty()) {
    std::cerr << "pagx render: failed to allocate bitmap\n";
    return {};
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.writablePixels(), pixmap.rowBytes())) {
    std::cerr << "pagx render: failed to read pixels from surface\n";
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

static bool WriteSourceClocks(SourceJSONWriter* json, const SVGExportSession& session,
                              int64_t elapsedUs) {
  json->append("[");
  bool first = true;
  for (const auto& driver : session.Drivers()) {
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

static float SourceLayerAlpha(const SVGFrameSnapshot& frame, size_t index, bool* visible,
                              bool* dependent) {
  float alpha = 1;
  size_t depth = 0;
  while (index != std::numeric_limits<size_t>::max()) {
    if (index >= frame.layers.size() || ++depth > frame.layers.size()) {
      *visible = false;
      return 0;
    }
    const auto& layer = frame.layers[index];
    *visible = *visible && layer.visible;
    *dependent = *dependent || !layer.filters.empty() || !layer.styles.empty() ||
                 layer.maskLayer != std::numeric_limits<size_t>::max() ||
                 layer.blendMode != tgfx::BlendMode::SrcOver || !layer.scrollRect.isEmpty();
    alpha *= layer.alpha;
    index = layer.parentLayer;
  }
  return alpha;
}

static const Node* SourceNode(const SVGInstanceLayerSnapshot& layer, const void* tag) {
  auto* node = static_cast<const Node*>(tag);
  return layer.contextDoc != nullptr && layer.contextDoc->ownsNode(node) ? node : nullptr;
}

static bool SourceInkPath(const tgfx::Path& path, const tgfx::LayerPaint& paint,
                          const tgfx::Matrix& documentMatrix, const tgfx::Rect& canvas,
                          tgfx::Path* ink) {
  *ink = path;
  if (paint.style == tgfx::PaintStyle::Stroke) {
    if (paint.stroke.width <= 0) {
      ink->reset();
      return true;
    }
    if (paint.pathEffect != nullptr && !paint.pathEffect->filterPath(ink)) return false;
    auto stroke = paint.stroke;
    if (paint.strokeAlign != tgfx::StrokeAlign::Center) stroke.width *= 2;
    if (!stroke.applyToPath(ink, documentMatrix.getMaxScale())) return false;
    if (paint.strokeAlign == tgfx::StrokeAlign::Inside) ink->addPath(path, tgfx::PathOp::Intersect);
    else if (paint.strokeAlign == tgfx::StrokeAlign::Outside)
      ink->addPath(path, tgfx::PathOp::Difference);
  }
  if (ink->isInverseFillType()) {
    tgfx::Matrix inverse = tgfx::Matrix::I();
    if (!documentMatrix.invert(&inverse)) return false;
    tgfx::Path window = {};
    window.addRect(canvas);
    window.transform(inverse);
    window.addPath(*ink, tgfx::PathOp::Intersect);
    *ink = window;
  }
  return true;
}

static bool WriteSourceColor(SourceJSONWriter* json, const tgfx::VectorPaintSnapshot& snapshot,
                             float layerAlpha) {
  auto color = snapshot.shaderIsSolid ? snapshot.shaderSolidColor : snapshot.colorSource.color;
  const float components[] = {
      color.red, color.green, color.blue,
      color.alpha * snapshot.scopePainterAlpha * snapshot.glyphAlpha * layerAlpha};
  json->append("[");
  for (size_t index = 0; index < 4; index++) {
    if (!std::isfinite(components[index])) return false;
    if (index > 0) json->append(",");
    json->number(std::round(std::clamp(components[index], 0.0f, 1.0f) * 255.0f));
  }
  json->append("]");
  return json->ok();
}

struct SourceFontResource {
  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
  std::string id = {};
  std::shared_ptr<tgfx::Data> bitmapData = nullptr;
  int width = 0;
  int height = 0;
  std::string kind = "font";
  std::shared_ptr<tgfx::Image> image = nullptr;
};

static std::string SourceFontId(const tgfx::Font& font, std::vector<SourceFontResource>* fonts) {
  auto typeface = font.getTypeface();
  if (typeface == nullptr) return {};
  for (const auto& resource : *fonts) {
    if (resource.typeface == typeface) return resource.id;
  }
  auto id = "source-font-" + std::to_string(fonts->size());
  fonts->push_back({std::move(typeface), id, nullptr, 0, 0});
  return id;
}

static std::string SourceGlyphBitmap(const tgfx::GlyphRun& run, size_t index,
                                     const tgfx::LayerPaint& paint, tgfx::Matrix* matrix,
                                     std::vector<SourceFontResource>* resources,
                                     const std::shared_ptr<SVGExportBudget>& budget) {
  auto* stroke = paint.style == tgfx::PaintStyle::Stroke ? &paint.stroke : nullptr;
  auto codec = run.font.getImage(run.glyphs[index], stroke, matrix);
  if (codec == nullptr || codec->width() <= 0 || codec->height() <= 0 ||
      static_cast<size_t>(codec->width()) > budget->limits.maxRasterEdge ||
      static_cast<size_t>(codec->height()) > budget->limits.maxRasterEdge ||
      !budget->consume(SVGBudgetKind::RasterPixels,
                       static_cast<size_t>(codec->width()) * static_cast<size_t>(codec->height())))
    return {};
  ImageResourceLimits limits = {};
  limits.maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
  if (!CheckImageResourceBudget(codec->width(), codec->height(), limits, true)) return {};
  tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false);
  if (bitmap.isEmpty()) return {};
  tgfx::Pixmap pixels(bitmap);
  if (!codec->readPixels(pixels.info(), pixels.writablePixels())) return {};
  auto encoded = tgfx::ImageCodec::Encode(pixels, tgfx::EncodedFormat::PNG, 100);
  if (encoded == nullptr || !budget->consume(SVGBudgetKind::EncodedBytes, encoded->size()))
    return {};
  auto id = "source-bitmap-" + std::to_string(resources->size());
  resources->push_back(
      {nullptr, id, std::move(encoded), codec->width(), codec->height(), "glyph-bitmap", nullptr});
  return id;
}

static std::string SourceImageId(const std::shared_ptr<tgfx::Image>& image,
                                 std::vector<SourceFontResource>* resources,
                                 const std::shared_ptr<SVGExportBudget>& budget,
                                 tgfx::Context* context) {
  if (image == nullptr) return {};
  for (const auto& resource : *resources) {
    if (resource.image == image) return resource.id;
  }
  if (image->width() <= 0 || image->height() <= 0) return {};
  std::shared_ptr<tgfx::Data> bytes = nullptr;
  if (context != nullptr) {
    ImageResourceLimits limits = {};
    limits.maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
    limits.maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
    if (!CheckImageResourceBudget(image->width(), image->height(), limits, true) ||
        !budget->consume(SVGBudgetKind::RasterPixels, static_cast<size_t>(image->width()) *
                                                          static_cast<size_t>(image->height())))
      return {};
    auto snapshot = SnapshotImageResource(image, limits, context);
    if (snapshot.state != ResourceState::Ready || snapshot.encodedData == nullptr ||
        !budget->consume(SVGBudgetKind::EncodedBytes, snapshot.encodedData->size()))
      return {};
    bytes = std::move(snapshot.encodedData);
  }
  auto id = "source-image-" + std::to_string(resources->size());
  resources->push_back(
      {nullptr, id, std::move(bytes), image->width(), image->height(), "image", image});
  return id;
}

static bool WriteSourceDraw(SourceJSONWriter* json, const SVGInstanceLayerSnapshot& layer,
                            const tgfx::VectorDrawOp& op, size_t paintIndex, size_t glyphOrdinal,
                            const tgfx::Path& path, const tgfx::Matrix& matrix, float alpha,
                            bool dependent, const tgfx::Rect& canvas, const std::string& fontId,
                            const tgfx::GlyphRun* run, size_t runIndex, size_t runBase,
                            const std::string& bitmapResourceId, const std::string& imageResourceId,
                            const std::shared_ptr<SVGExportBudget>& budget, bool* first) {
  const auto& paint = op.paints[paintIndex];
  const auto& snapshot = op.paintSnapshots[paintIndex];
  auto solid =
      snapshot.shaderIsSolid || snapshot.colorSource.kind == tgfx::VectorColorSnapshot::Kind::Solid;
  if (snapshot.scopePainterAlpha * snapshot.glyphAlpha * alpha <= 0) return true;
  tgfx::Path ink = path;
  if (bitmapResourceId.empty() && !SourceInkPath(path, paint, matrix, canvas, &ink)) return false;
  if (ink.isEmpty() && run == nullptr) return true;
  auto remaining = budget->remaining(SVGBudgetKind::GeometryPoints);
  auto points = path.countPoints() + ink.countPoints();
  if (points < 0 || !budget->consume(SVGBudgetKind::GeometryPoints, static_cast<size_t>(points)))
    return false;
  std::string pathData = {}, inkData = {};
  if (!TGFXPathToSVGString(path, &pathData, remaining / 3, 0.0001f) ||
      !TGFXPathToSVGString(ink, &inkData, remaining / 3, 0.0001f))
    return false;
  auto identity = SVGPreparedDrawIdentity(layer, op, glyphOrdinal, snapshot.role);
  if (identity.empty()) return false;
  if (!*first) json->append(",");
  *first = false;
  json->append("{\"id\":");
  json->string(identity);
  json->append(",\"kind\":");
  json->string(bitmapResourceId.empty() ? (run == nullptr ? "geometry" : "glyph") : "raster");
  json->append(",\"instancePath\":");
  json->string(layer.instancePath);
  json->append(",\"layerPath\":");
  json->string(layer.layerPath);
  json->append(",\"sourceNodeId\":");
  const auto* source = SourceNode(layer, op.sourceTag);
  if (source == nullptr) json->append("null");
  else
    json->string(source->id);
  json->append(",\"painterNodeId\":");
  const auto* painter = SourceNode(layer, op.painterTag);
  if (painter == nullptr) json->append("null");
  else
    json->string(painter->id);
  json->append(",\"role\":");
  json->string(snapshot.role == tgfx::VectorPaintSnapshot::Role::Base ? "base" : "overlay");
  json->append(",\"geometryOrdinal\":");
  json->integer(static_cast<int64_t>(op.geometryOrdinal));
  json->append(",\"copyOrdinal\":");
  json->integer(static_cast<int64_t>(layer.copyOrdinal));
  json->append(",\"pathData\":");
  json->string(pathData);
  json->append(",\"inkPathData\":");
  json->string(inkData);
  const auto pathBounds = path.getBounds();
  const auto inkBounds = ink.getBounds();
  auto coordinateMagnitude =
      std::max({std::fabs(pathBounds.left), std::fabs(pathBounds.top), std::fabs(pathBounds.right),
                std::fabs(pathBounds.bottom), std::fabs(inkBounds.left), std::fabs(inkBounds.top),
                std::fabs(inkBounds.right), std::fabs(inkBounds.bottom)});
  json->append(",\"pathErrorBound\":");
  json->number(matrix.getMaxScale() * (0.0001 + coordinateMagnitude * 1e-8));
  json->append(",\"matrix\":");
  json->matrix(matrix);
  json->append(",\"bounds\":");
  json->rect(matrix.mapRect(path.computeTightBounds()));
  json->append(",\"inkBounds\":");
  json->rect(matrix.mapRect(ink.computeTightBounds()));
  json->append(",\"fillRule\":");
  json->string(path.getFillType() == tgfx::PathFillType::EvenOdd ||
                       path.getFillType() == tgfx::PathFillType::InverseEvenOdd
                   ? "evenodd"
                   : "nonzero");
  json->append(",\"fillRGBA\":");
  if (bitmapResourceId.empty() && solid && paint.style != tgfx::PaintStyle::Stroke) {
    if (!WriteSourceColor(json, snapshot, alpha)) return false;
  } else
    json->append("null");
  json->append(",\"strokeRGBA\":");
  if (bitmapResourceId.empty() && solid && paint.style == tgfx::PaintStyle::Stroke) {
    if (!WriteSourceColor(json, snapshot, alpha)) return false;
  } else
    json->append("null");
  json->append(",\"strokeWidth\":");
  if (bitmapResourceId.empty() && paint.style == tgfx::PaintStyle::Stroke)
    json->number(paint.stroke.width);
  else
    json->append("null");
  json->append(",\"dependentPaint\":");
  json->append(dependent || !solid || !bitmapResourceId.empty() ||
                       paint.blendMode != tgfx::BlendMode::SrcOver
                   ? "true"
                   : "false");
  if (!bitmapResourceId.empty() || !imageResourceId.empty()) {
    json->append(",\"resourceId\":");
    json->string(bitmapResourceId.empty() ? imageResourceId : bitmapResourceId);
  }
  json->append(",\"copyIndices\":[");
  for (size_t index = 0; index < op.copyProvenance.size(); index++) {
    if (index > 0) json->append(",");
    json->integer(static_cast<int64_t>(op.copyProvenance[index].copyIndex));
  }
  json->append("]");
  if (run != nullptr) {
    json->append(",\"fontResourceId\":");
    json->string(fontId);
    json->append(",\"fontSize\":");
    json->number(run->font.getSize());
    json->append(",\"glyphId\":");
    json->integer(run->glyphs[runIndex]);
    json->append(",\"glyphOrdinal\":");
    json->integer(static_cast<int64_t>(glyphOrdinal));
    json->append(",\"runId\":");
    json->string(SVGPreparedDrawIdentity(layer, op, runBase, snapshot.role));
    json->append(",\"runIndex\":");
    json->integer(static_cast<int64_t>(runIndex));
    json->append(",\"runGlyphCount\":");
    json->integer(static_cast<int64_t>(run->glyphCount));
  }
  json->append("}");
  return json->ok();
}

static bool WriteSourceFonts(SourceJSONWriter* json, const std::vector<SourceFontResource>& fonts,
                             const std::shared_ptr<SVGExportBudget>& budget) {
  json->append("[");
  bool first = true;
  for (const auto& resource : fonts) {
    if (!first) json->append(",");
    first = false;
    json->append("{\"id\":");
    json->string(resource.id);
    if (resource.typeface == nullptr) {
      json->append(",\"kind\":");
      json->string(resource.kind);
      json->append(",\"width\":");
      json->integer(resource.width);
      json->append(",\"height\":");
      json->integer(resource.height);
      if (resource.bitmapData != nullptr) {
        json->append(",\"bytes\":");
        json->integer(static_cast<int64_t>(resource.bitmapData->size()));
        json->append(",\"dataUri\":");
        json->string("data:image/png;base64," +
                     Base64Encode(static_cast<const uint8_t*>(resource.bitmapData->data()),
                                  resource.bitmapData->size()));
      } else
        json->append(",\"fingerprintSource\":\"metadata-only-dimensions\"");
      json->append("}");
      continue;
    }
    json->append(",\"kind\":\"font\",\"family\":");
    json->string(resource.typeface->fontFamily());
    json->append(",\"style\":");
    json->string(resource.typeface->fontStyle());
    json->append(",\"unitsPerEm\":");
    json->integer(resource.typeface->unitsPerEm());
    auto stream = resource.typeface->openStream();
    if (stream != nullptr && stream->size() > 0) {
      auto bytes = stream->size();
      if (bytes > budget->limits.maxOutputBytes / 2 ||
          !budget->consume(SVGBudgetKind::EncodedBytes, bytes))
        return false;
      std::vector<uint8_t> data(bytes);
      if (stream->read(data.data(), data.size()) != data.size()) return false;
      json->append(",\"bytes\":");
      json->integer(static_cast<int64_t>(bytes));
      json->append(",\"dataUri\":");
      json->string("data:application/octet-stream;base64," +
                   Base64Encode(data.data(), data.size()));
    } else {
      json->append(",\"fingerprintSource\":\"owned-glyph-outlines\"");
    }
    json->append("}");
  }
  json->append("]");
  return json->ok();
}

static bool WriteSourceLayerDraws(SourceJSONWriter* json, const SVGFrameSnapshot& frame,
                                  size_t layerIndex, tgfx::LayerPlacement placement,
                                  const tgfx::Rect& canvas, std::vector<SourceFontResource>* fonts,
                                  const std::shared_ptr<SVGExportBudget>& budget, bool* first,
                                  tgfx::Context* context) {
  const auto& layer = frame.layers[layerIndex];
  bool visible = true, dependent = false;
  auto alpha = SourceLayerAlpha(frame, layerIndex, &visible, &dependent);
  if (!std::isfinite(alpha)) return false;
  if (!visible || alpha <= 0 || layer.runtimeLayer == nullptr) return true;
  SVGPreparedGlyphCursors glyphCursors = {};
  auto layerMatrix = layer.runtimeLayer->getRelativeMatrix(frame.root.get());
  for (const auto& op : layer.draws) {
    if (op.paints.size() != op.paintSnapshots.size()) return false;
    auto glyphBase =
        op.textBlob == nullptr ? 0 : SVGPreparedEmitter::TakeGlyphOrdinal(op, &glyphCursors);
    for (size_t paintIndex = 0; paintIndex < op.paints.size(); paintIndex++) {
      if (op.paints[paintIndex].placement != placement) continue;
      std::string imageId = {};
      const auto& color = op.paintSnapshots[paintIndex].colorSource;
      if (color.kind == tgfx::VectorColorSnapshot::Kind::ImagePattern) {
        imageId = SourceImageId(color.image, fonts, budget, context);
        if (imageId.empty()) return false;
      }
      auto matrix = op.matrix;
      matrix.postConcat(layerMatrix);
      if (op.shape != nullptr) {
        if (!WriteSourceDraw(json, layer, op, paintIndex, 0, op.shape->getPath(), matrix, alpha,
                             dependent, canvas, {}, nullptr, 0, 0, {}, imageId, budget, first))
          return false;
      } else if (op.textBlob != nullptr) {
        auto glyphOrdinal = glyphBase;
        for (const auto& run : *op.textBlob) {
          auto fontId = SourceFontId(run.font, fonts);
          auto runBase = glyphOrdinal;
          for (size_t index = 0; index < run.glyphCount; index++, glyphOrdinal++) {
            tgfx::Path path = {};
            std::string bitmapId = {};
            auto glyphMatrix = SVGPreparedEmitter::GlyphMatrix(run, index);
            if (run.font.hasColor() || !run.font.getPath(run.glyphs[index], &path)) {
              tgfx::Matrix bitmapMatrix = tgfx::Matrix::I();
              bitmapId = SourceGlyphBitmap(run, index, op.paints[paintIndex], &bitmapMatrix, fonts,
                                           budget);
              if (bitmapId.empty()) return false;
              const auto& resource = fonts->back();
              path.addRect(tgfx::Rect::MakeWH(static_cast<float>(resource.width),
                                              static_cast<float>(resource.height)));
              bitmapMatrix.postConcat(glyphMatrix);
              glyphMatrix = bitmapMatrix;
            }
            glyphMatrix.postConcat(matrix);
            if (!WriteSourceDraw(json, layer, op, paintIndex, glyphOrdinal, path, glyphMatrix,
                                 alpha, dependent, canvas, fontId, &run, index, runBase, bitmapId,
                                 imageId, budget, first))
              return false;
          }
        }
      }
    }
  }
  return true;
}

static bool WriteSourceLayerTree(SourceJSONWriter* json, const SVGFrameSnapshot& frame,
                                 size_t layerIndex,
                                 const std::vector<std::vector<size_t>>& children,
                                 const tgfx::Rect& canvas, std::vector<SourceFontResource>* fonts,
                                 const std::shared_ptr<SVGExportBudget>& budget, bool* first,
                                 tgfx::Context* context, size_t depth = 0) {
  if (depth > 256 ||
      !WriteSourceLayerDraws(json, frame, layerIndex, tgfx::LayerPlacement::Background, canvas,
                             fonts, budget, first, context))
    return false;
  for (auto child : children[layerIndex]) {
    if (!WriteSourceLayerTree(json, frame, child, children, canvas, fonts, budget, first, context,
                              depth + 1))
      return false;
  }
  return WriteSourceLayerDraws(json, frame, layerIndex, tgfx::LayerPlacement::Foreground, canvas,
                               fonts, budget, first, context);
}

static bool SerializeSourceFrame(const PAGXDocument& document, const RenderOptions& options,
                                 const SVGExportSession& session, const SVGFrameSnapshot& frame,
                                 const std::shared_ptr<SVGExportBudget>& budget,
                                 tgfx::Context* context, std::string* result) {
  SourceJSONWriter json(budget->limits.maxOutputBytes);
  json.append("{\"version\":1,\"origin\":\"actual-source-frame-oracle\",\"stateSource\":");
  json.string(options.svgNoAnimation ? "template-static" : "selected-runtime");
  json.append(",\"mode\":");
  json.string(options.svgNoAnimation ? "static" : "animated");
  json.append(",\"rootSelection\":");
  json.string(SVGRootSelectionName(options));
  json.append(",\"animationId\":");
  if (options.svgAnimation.selection == SVGAnimationSelection::Named)
    json.string(options.svgAnimation.animationId);
  else
    json.append("null");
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
  for (size_t index = 0; index < 4; index++) {
    if (index > 0) json.append(",");
    json.number(options.hasBackground ? std::round(background[index] * 255) : 0);
  }
  json.append("],\"colorSpace\":\"srgb\"},\"fonts\":[");
  for (size_t index = 0; index < options.fontFiles.size(); index++) {
    if (index > 0) json.append(",");
    json.string(options.fontFiles[index]);
  }
  json.append("],\"clocks\":");
  if (!WriteSourceClocks(&json, session, frame.elapsedUs)) return false;
  json.append(",\"draws\":[");
  std::vector<SourceFontResource> fonts = {};
  bool first = true;
  auto canvas = tgfx::Rect::MakeWH(document.width, document.height);
  std::vector<std::vector<size_t>> children(frame.layers.size());
  std::vector<size_t> roots = {};
  for (size_t index = 0; index < frame.layers.size(); index++) {
    auto parent = frame.layers[index].parentLayer;
    if (parent == std::numeric_limits<size_t>::max()) roots.push_back(index);
    else if (parent < index)
      children[parent].push_back(index);
    else
      return false;
  }
  for (auto root : roots) {
    if (!WriteSourceLayerTree(&json, frame, root, children, canvas, &fonts, budget, &first,
                              context))
      return false;
  }
  json.append("],\"resources\":");
  if (!WriteSourceFonts(&json, fonts, budget)) return false;
  json.append(",\"rasterEvidence\":{\"complete\":");
  json.append(options.svgSourceMetadataOnly ? "false" : "true");
  json.append(",\"imageOutput\":");
  json.string(options.outputFile);
  json.append(",\"region\":");
  json.rect(canvas);
  json.append("}}\n");
  if (!json.ok()) return false;
  *result = json.result();
  return true;
}

static tgfx::Bitmap RenderSVGReference(const std::shared_ptr<PAGXDocument>& document,
                                       const RenderOptions& options, FontConfig* effectiveFonts,
                                       const std::shared_ptr<SVGExportBudget>& budget,
                                       bool* metadataWritten) {
  SVGExportOptions exportOptions = {};
  exportOptions.fontConfig = effectiveFonts;
  exportOptions.exportAnimation = !options.svgNoAnimation;
  exportOptions.animation = options.svgAnimation;
  auto session = SVGExportSession::Make(document.get(), exportOptions, nullptr, budget);
  if (session == nullptr) {
    std::cerr << "pagx render: failed to build SVG reference actors\n";
    return {};
  }
  auto timeUs = options.hasTime ? static_cast<int64_t>(std::llround(options.timeSeconds * 1e6)) : 0;
  auto frame = session->PrepareFrame(timeUs);
  if (frame == nullptr || frame->root == nullptr) {
    std::cerr << "pagx render: failed to evaluate SVG reference frame\n";
    return {};
  }
  if (options.svgSourceMetadataOnly) {
    std::string sourceWitness = {};
    if (!SerializeSourceFrame(*document, options, *session, *frame, budget, nullptr,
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
    return {};
  }
  tgfx::Pixmap pixels(bitmap);
  if (!surface->readPixels(pixels.info(), pixels.writablePixels())) {
    std::cerr << "pagx render: failed to read SVG reference pixels\n";
    return {};
  }
  if (!options.svgSourceWitness.empty()) {
    std::string sourceWitness = {};
    if (!SerializeSourceFrame(*document, options, *session, *frame, budget, context,
                              &sourceWitness) ||
        !WriteStringToFile(sourceWitness, options.svgSourceWitness, "pagx render"))
      return {};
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
  std::shared_ptr<SVGExportBudget> referenceBudget = nullptr;
  if (options.svgReference) {
    referenceBudget = std::make_shared<SVGExportBudget>(SVGBudget{});
    if (!ValidateReachableInput(document.get(), SVGExportOptions{}, referenceBudget)) {
      std::cerr << "pagx render: " << referenceBudget->failureReason() << '\n';
      return {};
    }
  } else if (document->hasUnresolvedImports()) {
    std::cerr << "pagx render: error: unresolved import directive, run 'pagx resolve' first\n";
    return {};
  }

  FontConfig fontConfig = document->fontConfig();
  if (!LoadFontConfig(&fontConfig, options.fontFiles, options.fallbacks, "pagx render")) {
    return {};
  }
  document->applyLayout(&fontConfig);
  if (options.svgReference) {
    return RenderSVGReference(document, options, &fontConfig, referenceBudget, metadataWritten);
  }

  // Animated frame requested: evaluate the timelines at the requested playback time and render
  // through the runtime scene. PAGScene::Make() reuses the already-applied layout.
  if (options.hasTime) {
    return RenderAnimatedFrame(document, options);
  }

  bool hasTarget = !options.id.empty() || !options.xpath.empty();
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
    std::cerr << "pagx render: failed to build layer tree\n";
    return {};
  }

  if (hasTarget) {
    const Layer* targetPagxLayer = nullptr;
    if (!options.id.empty()) {
      auto* node = document->findNode(options.id);
      if (node == nullptr) {
        std::cerr << "pagx render: no node found with id '" << options.id << "'\n";
        return {};
      }
      if (node->nodeType() != NodeType::Layer) {
        std::cerr << "pagx render: node '" << options.id << "' is not a Layer\n";
        return {};
      }
      targetPagxLayer = static_cast<const Layer*>(node);
    } else {
      xmlDocPtr xmlDoc = xmlReadFile(options.inputFile.c_str(), nullptr, XML_PARSE_NONET);
      if (xmlDoc == nullptr) {
        std::cerr << "pagx render: failed to parse XML from '" << options.inputFile << "'\n";
        return {};
      }
      targetPagxLayer = EvaluateSingleXPath(xmlDoc, options.xpath, document.get(), "render");
      xmlFreeDoc(xmlDoc);
      if (targetPagxLayer == nullptr) {
        std::cerr << "pagx render: no matching Layer found\n";
        return {};
      }
    }
    targetTgfxLayer = buildResult.getLayer(targetPagxLayer);
    if (targetTgfxLayer == nullptr) {
      std::cerr << "pagx render: target Layer has no rendered layer\n";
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
    sourceWidth = options.hasCrop ? options.cropWidth : document->width;
    sourceHeight = options.hasCrop ? options.cropHeight : document->height;
    if (options.hasCrop) {
      offsetX = -options.cropX;
      offsetY = -options.cropY;
    }
  }

  int outputWidth = static_cast<int>(ceilf(sourceWidth * options.scale));
  int outputHeight = static_cast<int>(ceilf(sourceHeight * options.scale));
  if (outputWidth <= 0 || outputHeight <= 0) {
    std::cerr << "pagx render: output dimensions are zero\n";
    return {};
  }

  auto device = pag::Devices::MakeDefault();
  if (device == nullptr) {
    std::cerr << "pagx render: failed to create the GPU device\n";
    return {};
  }
  auto context = device->lockContext();
  if (context == nullptr) {
    std::cerr << "pagx render: failed to lock the GPU context\n";
    return {};
  }

  if (options.hasBackground) {
    displayList.setBackgroundColor(
        tgfx::Color(options.bgRed, options.bgGreen, options.bgBlue, options.bgAlpha));
  }

  auto surface = tgfx::Surface::Make(context, outputWidth, outputHeight);
  if (surface == nullptr) {
    device->unlock();
    std::cerr << "pagx render: failed to create surface (" << outputWidth << "x" << outputHeight
              << ")\n";
    return {};
  }

  if (targetTgfxLayer != nullptr) {
    auto canvas = surface->getCanvas();
    canvas->scale(options.scale, options.scale);
    canvas->translate(-offsetX, -offsetY);
    canvas->concat(targetTgfxLayer->getRelativeMatrix(rootLayer.get()));
    targetTgfxLayer->draw(canvas);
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
    std::cerr << "pagx render: failed to allocate bitmap\n";
    return {};
  }
  tgfx::Pixmap pixmap(bitmap);
  bool readSuccess = surface->readPixels(pixmap.info(), pixmap.writablePixels());
  device->unlock();
  if (!readSuccess) {
    std::cerr << "pagx render: failed to read pixels from surface\n";
    return {};
  }
  return bitmap;
}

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
    std::cerr << "pagx render: failed to encode image\n";
    return 1;
  }
  if (!WriteDataToFile(options.outputFile, encodedData)) {
    std::cerr << "pagx render: failed to write '" << options.outputFile << "'\n";
    return 1;
  }
  std::cout << "pagx render: wrote " << options.outputFile << " (" << bitmap.width() << "x"
            << bitmap.height() << ")\n";
  return 0;
}

}  // namespace pagx::cli
