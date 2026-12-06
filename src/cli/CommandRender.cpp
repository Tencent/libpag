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
#include <string>
#include <unordered_set>
#include <vector>
#include "cli/CliUtils.h"
#include "cli/XPathQuery.h"
#include "pag/pag.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGStateMachine.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGTimeline.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExternalFiles.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Node.h"
#include "pagx/types/Color.h"
#include "pagx/utils/VerifyUtils.h"
#include "renderer/LayerBuilder.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Paint.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/Pixmap.h"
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
  FontOptions fontOptions = {};
  // Render a legacy PAG file through the PAGFile/PAGPlayer pipeline instead of the PAGX scene
  // pipeline. Used by the migration comparison tooling to render a PAGX-exported .pag with the
  // legacy runtime.
  bool legacy = false;
  // When set, the document's animations are evaluated at this playback time (in seconds) and the
  // resulting frame is rendered through the runtime animation path (PAGScene + PAGTimeline) rather
  // than the static layer-tree path. Negative means "no time requested" (static render).
  bool hasTime = false;
  float timeSeconds = 0.0f;
  // Overlays the layout rectangles of slot and hotspot layers on the static render for inspection.
  bool showRoles = false;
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
      << "  --crop <x,y,w,h>          Crop region in document coordinates\n"
      << "  --id <id>                 Render only the Layer with the specified id\n"
      << "  --xpath <expr>            Render only the Layer matched by XPath expression\n"
      << "  --quality <0-100>         Encoding quality (default: 100)\n"
      << "  --background <color>      Background color (hex: #RRGGBB or #RRGGBBAA)\n"
      << "  --font <path[#index]>     Register a font file, optionally selecting a face of a TTC\n"
         "                            collection (can be specified multiple times)\n"
      << "  --font-key <family|style> Register the preceding --font under this key instead of the\n"
         "                            names stored in the file; the style may be empty\n"
      << "  --fallback <path[#index]|name>\n"
         "                            Add a fallback font file or system font name (can be\n"
         "                            specified multiple times)\n"
      << "  --legacy                  Render a legacy PAG file through the PAGPlayer pipeline\n"
         "                            (incompatible with --crop, --id, --xpath and --background)\n"
      << "  --show-roles              Overlay the layout rectangles of slot layers (translucent\n"
         "                            blue) and hotspot layers (red outline); incompatible with\n"
         "                            --time and --legacy\n";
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
      options->timeSeconds = strtof(argv[++i], &endPtr);
      if (endPtr == argv[i] || *endPtr != '\0' || !std::isfinite(options->timeSeconds) ||
          options->timeSeconds < 0.0f) {
        std::cerr << "pagx render: invalid time '" << argv[i] << "', must be a non-negative number "
                  << "of seconds\n";
        return 1;
      }
      options->hasTime = true;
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
    } else if (arg == "--legacy") {
      options->legacy = true;
    } else if (arg == "--show-roles") {
      options->showRoles = true;
    } else if (arg == "--font" || arg == "--font-key" || arg == "--fallback") {
      if (options->fontOptions.ParseArgument(argc, argv, &i, "pagx render") < 0) {
        return 2;
      }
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
  if (options->legacy) {
    for (const auto& font : options->fontOptions.fonts) {
      if (!font.family.empty()) {
        std::cerr << "pagx render: warning: --font-key is not supported by the legacy pipeline "
                     "and is ignored\n";
        break;
      }
    }
  }
  if (!options->id.empty() && !options->xpath.empty()) {
    std::cerr << "pagx render: --id and --xpath are mutually exclusive\n";
    return 1;
  }
  if (options->legacy && (options->hasCrop || !options->id.empty() || !options->xpath.empty() ||
                          options->hasBackground)) {
    std::cerr << "pagx render: --legacy cannot be combined with --crop, --id, --xpath or "
                 "--background\n";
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
  if (options->showRoles && (options->hasTime || options->legacy)) {
    // The role rectangles come from the static layer tree, which the animated and legacy paths
    // do not build.
    std::cerr << "pagx render: --show-roles cannot be combined with --time or --legacy\n";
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

// Renders a single animation frame through the runtime animation path. The document's default
// timeline (spec 8.1.1 / C23: the root scope's first Animation or StateMachine in declaration
// order) is positioned at the requested playback time before drawing, so an animated element's
// alpha / position / color reflect that time. An Animation timeline seeks directly; a
// StateMachine has no progress interface, so it advances from its initial state in frame steps
// up to the requested time (the same semantics the comparison page uses). Static documents (no
// animations) fall through to a plain draw, which is equivalent to the layer-tree path at the
// default state.
static tgfx::Bitmap RenderAnimatedFrame(const std::shared_ptr<PAGXDocument>& document,
                                        const RenderOptions& options) {
  auto scene = PAGScene::Make(document);
  if (scene == nullptr) {
    std::cerr << "pagx render: failed to build animation scene\n";
    return {};
  }

  auto timeUs = static_cast<int64_t>(llround(static_cast<double>(options.timeSeconds) * 1e6));
  auto defaultTimeline = scene->getDefaultTimeline();
  if (defaultTimeline != nullptr) {
    auto animation = std::dynamic_pointer_cast<PAGAnimation>(defaultTimeline);
    if (animation != nullptr) {
      animation->setCurrentTime(timeUs);
      animation->apply(1.0f);
    } else {
      auto stateMachine = std::dynamic_pointer_cast<PAGStateMachine>(defaultTimeline);
      if (stateMachine != nullptr) {
        constexpr int64_t FrameStepUs = 16667;
        auto advanced = static_cast<int64_t>(0);
        while (advanced < timeUs) {
          auto step = std::min(FrameStepUs, timeUs - advanced);
          stateMachine->advance(step);
          advanced += step;
        }
      }
    }
  }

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

// Renders a legacy PAG file through the PAGFile/PAGPlayer pipeline: the composition auto-fits
// the offscreen surface (PAGPlayer's default matrix scales it), --time maps to the playback
// progress, and --scale drives the surface size.
static tgfx::Bitmap RenderLegacyFrame(const RenderOptions& options) {
  // The legacy pipeline resolves text through pag::PAGFont registrations only (no system
  // substitution), so --font/--fallback must register into the legacy FontManager as well or
  // text layers of unregistered families render no glyphs at all.
  for (const auto& font : options.fontOptions.fonts) {
    if (tgfx::Typeface::MakeFromPath(font.path, font.ttcIndex) == nullptr) {
      std::cerr << "pagx render: failed to load font '" << font.path << "'\n";
      return {};
    }
    pag::PAGFont::RegisterFont(font.path, font.ttcIndex);
  }
  std::vector<std::string> fallbackPaths = {};
  std::vector<int> fallbackIndices = {};
  std::vector<std::string> fallbackNames = {};
  for (const auto& fallback : options.fontOptions.fallbacks) {
    std::string path = {};
    int ttcIndex = 0;
    if (ParseFontPath(fallback, &path, &ttcIndex) &&
        tgfx::Typeface::MakeFromPath(path, ttcIndex) != nullptr) {
      fallbackPaths.push_back(path);
      fallbackIndices.push_back(ttcIndex);
    } else {
      fallbackNames.push_back(fallback);
    }
  }
  if (!fallbackPaths.empty()) {
    pag::PAGFont::SetFallbackFontPaths(fallbackPaths, fallbackIndices);
  }
  if (!fallbackNames.empty()) {
    pag::PAGFont::SetFallbackFontNames(fallbackNames);
  }
  auto pagFile = pag::PAGFile::Load(options.inputFile);
  if (pagFile == nullptr) {
    std::cerr << "pagx render: failed to load legacy PAG '" << options.inputFile << "'\n";
    return {};
  }
  auto width = static_cast<int>(ceilf(pagFile->width() * options.scale));
  auto height = static_cast<int>(ceilf(pagFile->height() * options.scale));
  if (width <= 0 || height <= 0) {
    std::cerr << "pagx render: output dimensions are zero\n";
    return {};
  }
  auto surface = pag::PAGSurface::MakeOffscreen(width, height);
  if (surface == nullptr) {
    std::cerr << "pagx render: failed to create surface (" << width << "x" << height << ")\n";
    return {};
  }
  auto player = std::make_shared<pag::PAGPlayer>();
  player->setSurface(surface);
  player->setComposition(pagFile);
  if (options.hasTime) {
    auto duration = pagFile->duration();
    player->setProgress(
        duration > 0 ? static_cast<double>(options.timeSeconds) * 1000000.0 / duration : 0.0);
  }
  player->flush();
  tgfx::Bitmap bitmap(width, height, false, false);
  if (bitmap.isEmpty()) {
    std::cerr << "pagx render: failed to allocate bitmap\n";
    return {};
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pag::ColorType::RGBA_8888, pag::AlphaType::Premultiplied,
                           pixmap.writablePixels(), pixmap.rowBytes())) {
    std::cerr << "pagx render: failed to read pixels from surface\n";
    return {};
  }
  return bitmap;
}

static constexpr float ROLE_OUTLINE_WIDTH = 2.0f;

// True if the layer and every ancestor up to and including drawnLayer are visible. A layer outside
// the drawnLayer subtree is not part of the output.
static bool IsDrawnUnder(const tgfx::Layer* layer, const tgfx::Layer* drawnLayer) {
  for (auto* current = layer; current != nullptr; current = current->parent()) {
    if (!current->visible()) {
      return false;
    }
    if (current == drawnLayer) {
      return true;
    }
  }
  return false;
}

static void DrawRoleRectangles(tgfx::Canvas* canvas, const std::vector<const Layer*>& roleLayers,
                               LayerRole role, const LayerBuilderSession& session,
                               const tgfx::Layer* rootLayer, const tgfx::Layer* drawnLayer,
                               const tgfx::Matrix& rootToSurface, const tgfx::Paint& paint) {
  for (auto* roleLayer : roleLayers) {
    auto size = roleLayer->layoutBounds();
    if (roleLayer->role != role || !(size.width > 0.0f) || !(size.height > 0.0f)) {
      continue;
    }
    for (const auto& tgfxLayer : session.getTgfxLayers(roleLayer)) {
      if (!IsDrawnUnder(tgfxLayer.get(), drawnLayer)) {
        continue;
      }
      tgfx::Path path = {};
      path.addRect(tgfx::Rect::MakeWH(size.width, size.height));
      path.transform(rootToSurface * tgfxLayer->getRelativeMatrix(rootLayer));
      canvas->drawPath(path, paint);
    }
  }
}

// Draws the layout rectangle of every visible slot and hotspot layer drawn under drawnLayer, one
// per Composition instance. The rectangles are mapped to surface pixels before drawing, so the
// hotspot outline keeps the same width at any scale. Slots are filled first and hotspot outlines
// go on top.
static void DrawRoleOverlay(tgfx::Canvas* canvas, const PAGXDocument* document,
                            const LayerBuilderSession& session, const tgfx::Layer* rootLayer,
                            const tgfx::Layer* drawnLayer, const tgfx::Matrix& rootToSurface) {
  std::vector<const Layer*> roleLayers = {};
  std::unordered_set<const Composition*> visitedCompositions = {};
  for (auto* layer : document->layers) {
    CollectRoleLayers(layer, &visitedCompositions, &roleLayers);
  }
  canvas->resetMatrix();
  tgfx::Paint slotPaint = {};
  slotPaint.setColor(tgfx::Color(0.0f, 0.47f, 1.0f, 0.35f));
  DrawRoleRectangles(canvas, roleLayers, LayerRole::Slot, session, rootLayer, drawnLayer,
                     rootToSurface, slotPaint);
  tgfx::Paint hotspotPaint = {};
  hotspotPaint.setColor(tgfx::Color::Red());
  hotspotPaint.setStyle(tgfx::PaintStyle::Stroke);
  hotspotPaint.setStrokeWidth(ROLE_OUTLINE_WIDTH);
  DrawRoleRectangles(canvas, roleLayers, LayerRole::Hotspot, session, rootLayer, drawnLayer,
                     rootToSurface, hotspotPaint);
}

static tgfx::Bitmap RenderCore(const RenderOptions& options) {
  if (options.legacy) {
    return RenderLegacyFrame(options);
  }
  auto document = LoadDocument(options.inputFile, "pagx render");
  if (document == nullptr) {
    return {};
  }
  if (document->hasUnresolvedImports()) {
    std::cerr << "pagx render: error: unresolved import directive, run 'pagx resolve' first\n";
    return {};
  }
  // Load external sub PAGX files and images from the input's directory (interface draft §5) so
  // locally rendered XML documents show the same sub-document content as an exported v4 file.
  // Decoded v4 documents are self-contained, so the call is a no-op for them.
  auto baseDir = std::filesystem::path(options.inputFile).parent_path().string();
  PAGXExternalFiles::Load(document.get(), baseDir);

  FontConfig fontConfig = {};
  if (!LoadFontConfig(&fontConfig, options.fontOptions.fonts, options.fontOptions.fallbacks,
                      "pagx render")) {
    return {};
  }
  document->applyLayout(&fontConfig);

  // Animated frame requested: evaluate the timelines at the requested playback time and render
  // through the runtime scene. PAGScene::Make() reuses the already-applied layout.
  if (options.hasTime) {
    return RenderAnimatedFrame(document, options);
  }

  bool hasTarget = !options.id.empty() || !options.xpath.empty();
  std::shared_ptr<tgfx::Layer> rootLayer = nullptr;
  std::shared_ptr<tgfx::Layer> targetTgfxLayer = nullptr;
  LayerBuildResult buildResult = {};
  // The session keeps every tgfx copy of a layer that sits in a Composition referenced more than
  // once, which the role overlay needs.
  LayerBuilderSession session = {};

  if (hasTarget || options.showRoles) {
    buildResult = session.build(document.get());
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

  tgfx::Matrix rootToSurface = tgfx::Matrix::MakeScale(options.scale);
  if (targetTgfxLayer != nullptr) {
    auto canvas = surface->getCanvas();
    canvas->scale(options.scale, options.scale);
    canvas->translate(-offsetX, -offsetY);
    canvas->concat(targetTgfxLayer->getRelativeMatrix(rootLayer.get()));
    targetTgfxLayer->draw(canvas);
    rootToSurface.preTranslate(-offsetX, -offsetY);
  } else {
    displayList.setZoomScale(options.scale);
    if (offsetX != 0.0f || offsetY != 0.0f) {
      displayList.setContentOffset(offsetX * options.scale, offsetY * options.scale);
    }
    displayList.render(surface.get());
    rootToSurface.preTranslate(offsetX, offsetY);
  }
  if (options.showRoles) {
    auto* drawnLayer = targetTgfxLayer != nullptr ? targetTgfxLayer.get() : rootLayer.get();
    DrawRoleOverlay(surface->getCanvas(), document.get(), session, rootLayer.get(), drawnLayer,
                    rootToSurface);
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
  return RenderCore(options);
}

int RunRender(int argc, char* argv[]) {
  RenderOptions options = {};
  auto parseResult = ParseRenderOptions(argc, argv, &options);
  if (parseResult != 0) {
    return parseResult == -1 ? 0 : parseResult;
  }
  auto bitmap = RenderCore(options);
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
