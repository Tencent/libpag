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

#include "cli/CommandResolve.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_set>
#include "base/utils/MathUtil.h"
#include "cli/CliUtils.h"
#include "cli/CommandImport.h"
#include "cli/ImageStorage.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Group.h"
#include "pagx/utils/ImportFormat.h"
#include "pagx/utils/ImportResources.h"

namespace pagx::cli {

struct ResolveOptions {
  std::string inputFile = {};
  std::string outputFile = {};
  ImportFormatOptions formatOptions = {};
  // How image resources are stored in the resolved PAGX. Defaults to writing image files next to
  // the output (External); `--images embed` inlines them as base64 data URIs instead.
  ImageStorageMode imageStorage = ImageStorageMode::External;
  // Directory used to resolve relative image `source` paths (e.g. inline-SVG <image href>) to real
  // files. Defaults to the input file's directory.
  std::string imageBaseDir = {};
  // True when --images or --image-base-dir was passed, forcing an image pass (and file write) even
  // when there were no import directives to resolve.
  bool imageStorageRequested = false;
};

static void PrintResolveUsage() {
  std::cout
      << "Usage: pagx resolve <file> [options]\n"
      << "\n"
      << "Resolve all import directives in a PAGX file into native PAGX nodes.\n"
      << "Expands inline <svg> elements and external file references (import attribute)\n"
      << "within Layers.\n"
      << "\n"
      << "Options:\n"
      << "  -o, --output <file>         Output PAGX file (default: overwrite input)\n"
      << "  --images <mode>             How image resources are stored: 'external' (default;\n"
      << "                              write image files next to the output PAGX and keep the\n"
      << "                              relative path) or 'embed' (inline as base64 data URIs)\n"
      << "  --image-base-dir <dir>      Directory to resolve relative image paths against\n"
      << "                              (default: the input file's directory)\n"
      << "\n"
      << "Format-specific options are shared with `pagx import`;\n"
      << "see `pagx import --help` for details.\n"
      << "\n"
      << "Examples:\n"
      << "  pagx resolve design.pagx                # resolve in place\n"
      << "  pagx resolve design.pagx -o out.pagx    # resolve to new file\n";
}

static int ParseResolveOptions(int argc, char* argv[], ResolveOptions* options) {
  int i = 1;
  while (i < argc) {
    std::string arg = argv[i];
    if ((arg == "--output" || arg == "-o") && i + 1 < argc) {
      options->outputFile = argv[++i];
    } else if (arg == "--images" && i + 1 < argc) {
      std::string mode = argv[++i];
      if (!ParseImageStorageMode(mode, &options->imageStorage)) {
        std::cerr << "pagx resolve: error: invalid --images value '" << mode
                  << "' (expected 'external' or 'embed')\n";
        return 1;
      }
      options->imageStorageRequested = true;
    } else if (arg == "--image-base-dir" && i + 1 < argc) {
      options->imageBaseDir = argv[++i];
      options->imageStorageRequested = true;
    } else if (arg == "--help" || arg == "-h") {
      PrintResolveUsage();
      return -1;
    } else if (arg == "--svg-no-expand-use" || arg == "--svg-flatten-transforms" ||
               arg == "--svg-preserve-unknown") {
      // Format-specific options — handled by ParseFormatOptions below.
    } else if (arg[0] == '-') {
      std::cerr << "pagx resolve: error: unknown option '" << arg << "'\n";
      return 1;
    } else if (options->inputFile.empty()) {
      options->inputFile = arg;
    } else {
      std::cerr << "pagx resolve: error: unexpected argument '" << arg << "'\n";
      return 1;
    }
    i++;
  }

  if (options->inputFile.empty()) {
    std::cerr << "pagx resolve: error: missing input file\n";
    return 1;
  }

  if (options->outputFile.empty()) {
    options->outputFile = options->inputFile;
  }

  ParseFormatOptions(argc, argv, &options->formatOptions);
  return 0;
}

//--------------------------------------------------------------------------------------------------
// Resolve logic
//--------------------------------------------------------------------------------------------------

// A Group's position/scale/rotation fields can represent a matrix whose axes remain orthogonal.
// Compare the normalized axis dot product so the result does not depend on the matrix scale.
// Degenerate axes are kept as Layers because the decomposition below cannot recover their rotation.
static bool CanDowngradeMatrixToGroup(const Matrix& matrix) {
  float xLength = std::hypot(matrix.a, matrix.b);
  float yLength = std::hypot(matrix.c, matrix.d);
  if (pag::FloatNearlyZero(xLength) || pag::FloatNearlyZero(yLength)) {
    return false;
  }
  float normalizedDot =
      (matrix.a / xLength) * (matrix.c / yLength) + (matrix.b / xLength) * (matrix.d / yLength);
  return pag::FloatNearlyZero(normalizedDot);
}

static bool ResolveOneLayer(Layer* layer, const std::string& baseDir,
                            const ImportFormatOptions& formatOptions, PAGXDocument* doc) {
  bool hasImportSource = !layer->importDirective.source.empty();
  bool hasImportContent = !layer->importDirective.content.empty();

  if (!hasImportSource && !hasImportContent) {
    return false;  // Nothing to resolve.
  }

  // Check for conflicting contents or children. An attached mask (e.g. a contour mask synthesised
  // from an animated CSS clip-path, or an alpha/luminance mask-image) lives as an invisible,
  // layout-excluded child in `layer->children` alongside `layer->mask`; that does not conflict with
  // expanding the inline <svg> into `layer->contents`, so permit resolve when the layer's only
  // "extra" content is its own mask layer (the masked inline SVG then resolves normally).
  bool onlyMaskChild = layer->contents.empty() && layer->mask != nullptr &&
                       layer->children.size() == 1 && layer->children.front() == layer->mask;
  if ((!layer->contents.empty() || !layer->children.empty()) && !onlyMaskChild) {
    std::string desc =
        hasImportSource ? ("import=\"" + layer->importDirective.source + "\"") : "inline <svg>";
    std::cerr << "pagx resolve: warning: Layer";
    if (!layer->id.empty()) {
      std::cerr << " '" << layer->id << "'";
    }
    std::cerr << " has " << desc << " but also contains other contents or children"
              << " — skipping resolve for this layer\n";
    return false;
  }

  ImportResult result;
  std::string resolvedFromDesc;

  if (hasImportSource) {
    auto filePath = JoinPath(baseDir, layer->importDirective.source);
    result = ImportFile(filePath, layer->importDirective.format, formatOptions, layer->width,
                        layer->height);
    resolvedFromDesc = layer->importDirective.source;
  } else {
    result = ImportString(layer->importDirective.content, layer->importDirective.format,
                          formatOptions, layer->width, layer->height);
    resolvedFromDesc = "inline svg";
  }

  if (!result.error.empty()) {
    std::cerr << "pagx resolve: error: " << result.error << "\n";
    return false;
  }
  for (auto& warning : result.warnings) {
    std::cerr << "pagx resolve: warning: " << warning << "\n";
  }

  auto& svgDoc = result.document;
  if (!hasImportSource) {
    ResolveImportResources(svgDoc.get(), baseDir);
  }

  // A previously applied layout mounts the inline import as a sub-document; detach it before
  // flattening so the layer renders the flattened contents instead of the composition reference.
  doc->detachInlineImport(layer);

  // Update Layer dimensions from source. Keep existing absolute or percentage values untouched.
  if (std::isnan(layer->width) && std::isnan(layer->percentWidth) && svgDoc->width > 0) {
    layer->width = svgDoc->width;
  }
  if (std::isnan(layer->height) && std::isnan(layer->percentHeight) && svgDoc->height > 0) {
    layer->height = svgDoc->height;
  }

  // Collect the effective element layers from the conversion result. Root elements (e.g. <svg>)
  // become wrapper Layers whose actual content is in their children. If such a wrapper is a plain
  // shell (no own contents, no extra attributes), unwrap it and use its children as the effective
  // element layers. Otherwise, keep the wrapper itself.
  std::vector<Layer*> elementLayers;
  for (auto* svgLayer : svgDoc->layers) {
    bool isPlainWrapper =
        IsLayerShell(svgLayer) && svgLayer->contents.empty() && !svgLayer->children.empty();
    if (isPlainWrapper) {
      for (auto* child : svgLayer->children) {
        elementLayers.push_back(child);
      }
    } else {
      elementLayers.push_back(svgLayer);
    }
  }

  // Determine how to embed element layers into the parent layer.
  // - Single clean layer (no extra attributes): unpack its contents directly.
  // - Multiple layers, all downgradable to Group: wrap each in a Group for painter isolation.
  // - Otherwise: keep ALL as child Layers (partial downgrade forbidden — contents render behind
  //   children, so mixing would change the paint order).
  bool canUnpack = false;
  bool canDowngradeAll = false;
  if (elementLayers.size() == 1) {
    auto* single = elementLayers[0];
    canUnpack = IsLayerShell(single) && single->children.empty();
  } else if (elementLayers.size() > 1) {
    canDowngradeAll = true;
    for (auto* el : elementLayers) {
      if (!el->children.empty() || HasLayerOnlyFeatures(el) ||
          !CanDowngradeMatrixToGroup(el->matrix)) {
        canDowngradeAll = false;
        break;
      }
    }
  }

  if (canUnpack) {
    for (auto* element : elementLayers[0]->contents) {
      layer->contents.push_back(element);
    }
  } else if (canDowngradeAll) {
    // Wrap every element layer uniformly in its own Group so sibling shapes stay at the same
    // depth (peer Groups), preserving the source hierarchy. Flattening only the first layer's
    // contents while wrapping the rest would break that symmetry and is unnecessary — a trailing
    // painter is isolated by its enclosing Group either way. Structurally, this uses the same
    // all-siblings Group strategy as PAGXOptimizer::DowngradeShellChildren, while also supporting
    // transformable non-identity matrices here.
    for (auto* elemLayer : elementLayers) {
      if (elemLayer->contents.empty() && elemLayer->customData.empty()) {
        continue;
      }
      auto m = elemLayer->matrix;
      auto* group = doc->makeNode<Group>();
      group->elements = std::move(elemLayer->contents);
      group->customData = std::move(elemLayer->customData);
      group->sourceLine = elemLayer->sourceLine;
      group->endLine = elemLayer->endLine;
      if (!elemLayer->matrix.isIdentity()) {
        group->position = {m.tx, m.ty};
        if (m.a != 1 || m.b != 0 || m.c != 0 || m.d != 1) {
          float sx = std::sqrt(m.a * m.a + m.b * m.b);
          float sy = std::sqrt(m.c * m.c + m.d * m.d);
          float det = m.a * m.d - m.b * m.c;
          if (det < 0) {
            sy = -sy;
          }
          float rot = pag::RadiansToDegrees(std::atan2(m.b, m.a));
          group->scale = {sx, sy};
          group->rotation = rot;
        }
      }
      layer->contents.push_back(group);
    }
  } else {
    for (auto* elemLayer : elementLayers) {
      layer->children.push_back(elemLayer);
    }
  }

  // Transfer ownership of all nodes from the imported document to the target document.
  // adoptNodes() renames the auto-numbered importer ids (image1, path1, ...) first: they collide
  // across separately resolved SVGs and with the host document's own ids, and adopting them
  // unrenamed would report duplicates or hijack the host's "@id" references.
  // adoptNodes() drains svgDoc, so its layer list goes with the nodes.
  doc->adoptNodes(*svgDoc);

  // Clear import fields and set resolved marker.
  layer->importDirective.source.clear();
  layer->importDirective.format.clear();
  layer->importDirective.content.clear();
  layer->importDirective.resolvedFrom = resolvedFromDesc;

  return true;
}

// Each inline <svg> is imported by its own SVGImporter instance, which numbers auto-generated ids
// (image1, path1, color1, ...) from scratch. When several inline SVGs in one document are resolved
// and their nodes merged into the same target document, those counters collide — e.g. two
// unrelated <image> elements both become Image id="image1". ResolveOneLayer renames the colliding
// ids (via PAGXDocument::renameCollidingIds) before each adoptNodes() call, so the merged document
// has unique ids by construction.

static void ResolveLayers(const std::vector<Layer*>& layers, const std::string& baseDir,
                          const ImportFormatOptions& formatOptions, PAGXDocument* doc,
                          int& resolvedCount, int& errorCount,
                          std::unordered_set<const Layer*>* visited) {
  for (auto* layer : layers) {
    // Imported content can reference a layer that already contains the import, so track visited
    // nodes instead of relying on the authored tree alone.
    if (layer == nullptr || !visited->insert(layer).second) {
      continue;
    }
    bool hasImport =
        !LayerHasDeclaredComposition(layer, doc) &&
        (!layer->importDirective.source.empty() || !layer->importDirective.content.empty());
    if (hasImport) {
      if (ResolveOneLayer(layer, baseDir, formatOptions, doc)) {
        resolvedCount++;
      } else if (!layer->importDirective.source.empty() ||
                 !layer->importDirective.content.empty()) {
        // ResolveOneLayer returned false and fields are still set — this is an error,
        // not a skip (skips clear the fields themselves or leave them for re-resolve).
        errorCount++;
      }
    }
    // Recurse into child layers.
    ResolveLayers(layer->children, baseDir, formatOptions, doc, resolvedCount, errorCount, visited);
  }
}

//--------------------------------------------------------------------------------------------------
// Reusable document resolve
//--------------------------------------------------------------------------------------------------

ResolveStats ResolveDocument(PAGXDocument* doc, const std::string& baseDir,
                             const ImportFormatOptions& formatOptions) {
  ResolveStats stats = {};
  if (doc == nullptr) {
    return stats;
  }

  if (DocumentHasConflictingImportSources(doc)) {
    std::cerr
        << "pagx resolve: error: Layer cannot declare both 'composition' and 'import' sources\n";
    stats.errorCount++;
    return stats;
  }
  std::unordered_set<const Layer*> visited = {};
  ResolveLayers(doc->layers, baseDir, formatOptions, doc, stats.resolvedCount, stats.errorCount,
                &visited);

  // Also resolve in Composition layers.
  // Snapshot the compositions before resolving: ResolveLayers() can detach an inline import, and
  // PAGXDocument::detachInlineImport() then calls removeNodes(), which erases entries from
  // doc->nodes. Iterating nodes directly would invalidate the range-for's cached end and hand back
  // dangling unique_ptrs (a virtual call on a destroyed node), so walk a stable snapshot and skip
  // entries that an earlier detach already removed.
  std::vector<Composition*> compositions = {};
  for (auto& node : doc->nodes) {
    if (node->nodeType() == NodeType::Composition && !doc->isMountedComposition(node.get())) {
      compositions.push_back(static_cast<Composition*>(node.get()));
    }
  }
  for (auto* comp : compositions) {
    if (!doc->ownsNode(comp)) {
      continue;
    }
    ResolveLayers(comp->layers, baseDir, formatOptions, doc, stats.resolvedCount, stats.errorCount,
                  &visited);
  }

  return stats;
}

//--------------------------------------------------------------------------------------------------
// Dropping unresolvable directives
//--------------------------------------------------------------------------------------------------

static void DropUnresolvedInLayers(const std::vector<Layer*>& layers, int& droppedCount,
                                   std::unordered_set<const Layer*>* visited) {
  for (auto* layer : layers) {
    if (layer == nullptr || !visited->insert(layer).second) {
      continue;
    }
    if (LayerHasUnresolvedImport(layer)) {
      // The directive could not be expanded (e.g. an unreachable external SVG). Clear it so the
      // Layer is a plain, directive-free box instead of a dangling reference that `pagx render`
      // would reject. The Layer's own attributes (size/position/id/data-*) are preserved.
      layer->importDirective.source.clear();
      layer->importDirective.content.clear();
      layer->importDirective.format.clear();
      droppedCount++;
    }
    DropUnresolvedInLayers(layer->children, droppedCount, visited);
  }
}

int DropUnresolvedDirectives(PAGXDocument* doc) {
  if (doc == nullptr) {
    return 0;
  }
  int droppedCount = 0;
  std::unordered_set<const Layer*> visited = {};
  DropUnresolvedInLayers(doc->layers, droppedCount, &visited);
  for (auto& node : doc->nodes) {
    if (node->nodeType() == NodeType::Composition && !doc->isMountedComposition(node.get())) {
      auto* comp = static_cast<Composition*>(node.get());
      DropUnresolvedInLayers(comp->layers, droppedCount, &visited);
    }
  }
  return droppedCount;
}

//--------------------------------------------------------------------------------------------------
// Entry point
//--------------------------------------------------------------------------------------------------

int RunResolve(int argc, char* argv[]) {
  ResolveOptions options = {};
  auto parseResult = ParseResolveOptions(argc, argv, &options);
  if (parseResult != 0) {
    return parseResult == -1 ? 0 : parseResult;
  }

  auto doc = LoadDocument(options.inputFile, "pagx resolve");
  if (doc == nullptr) {
    return 1;
  }

  auto baseDir = GetDirectory(options.inputFile);
  auto stats = ResolveDocument(doc.get(), baseDir, options.formatOptions);
  int resolvedCount = stats.resolvedCount;
  int errorCount = stats.errorCount;

  // Nothing to resolve and no image work requested: leave the file untouched.
  if (resolvedCount == 0 && errorCount == 0 && !options.imageStorageRequested) {
    return 0;
  }

  if (resolvedCount > 0 || errorCount > 0) {
    // Always run the optimizer so the resolve output is stable regardless of whether the input
    // contained imports or already-authored structure. The optimizer is conservative: any Layer
    // carrying id/name/customData/layout/constraints (typical hand-authored content) is untouched,
    // so this only cleans up the newly inlined import payload.
    auto optimizeResult = PAGXOptimizer::Optimize(doc.get());
    if (!optimizeResult.converged) {
      std::cerr << "pagx resolve: warning: PAGXOptimizer did not converge within "
                << optimizeResult.iterationsUsed << " iteration(s); output may be sub-optimal\n";
    }
  }

  // Normalise image resources to the requested storage mode. Inline-SVG <image href> paths created
  // during resolve are relative to the original document location, so the input directory is the
  // default base; copied files land next to the output PAGX.
  {
    ImageStorageOptions imageOptions = {};
    imageOptions.mode = options.imageStorage;
    imageOptions.baseDir = !options.imageBaseDir.empty() ? options.imageBaseDir : baseDir;
    // PAGXImporter::FromFile prefixes relative Image sources with the input file's directory; strip
    // that back off to recover the authored `source`, independently of the (possibly overridden)
    // base dir used to locate loose files.
    imageOptions.documentDir = baseDir;
    imageOptions.outputDir = GetDirectory(options.outputFile);
    ApplyImageStorage(doc.get(), imageOptions, "pagx resolve");
  }

  auto xml = PAGXExporter::ToXML(*doc);
  std::ofstream out(options.outputFile);
  if (!out.is_open()) {
    std::cerr << "pagx resolve: error: failed to write '" << options.outputFile << "'\n";
    return 1;
  }
  out << xml;

  std::cout << "pagx resolve: resolved " << resolvedCount << " import(s)";
  if (errorCount > 0) {
    std::cout << ", " << errorCount << " error(s)";
  }
  std::cout << ", wrote " << options.outputFile << "\n";
  return errorCount > 0 ? 1 : 0;
}

}  // namespace pagx::cli
