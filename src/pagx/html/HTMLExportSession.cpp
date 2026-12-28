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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <regex>
#include "pagx/html/HTMLPage.h"
#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CColorBinding.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/OutputView.h"
#if defined(PAG_BUILD_HTML) || defined(PAG_BUILD_PPT)
#include "pagx/utils/MemZipWriter.h"
#endif

namespace pagx {

HTMLExportOptions NormalizeHTMLExportOptions(const HTMLExportOptions& options) {
  HTMLExportOptions result = {};
  result.rasterScale =
      ReadExportOption(options, offsetof(HTMLExportOptions, rasterScale), result.rasterScale);
  result.extractStyleSheet = ReadExportOption(
      options, offsetof(HTMLExportOptions, extractStyleSheet), result.extractStyleSheet);
  result.bakeUnsupported = ReadExportOption(options, offsetof(HTMLExportOptions, bakeUnsupported),
                                            result.bakeUnsupported);
  return result;
}

namespace {
namespace fs = std::filesystem;
using d2c::Frame;
bool Fail(std::string* error, const std::string& message) {
  if (error) *error = message;
  return false;
}

struct Session {
  PAGXDocument& document;
  const HTMLExportRequest& options;
  HTMLD2CReport* report;
  std::string* error;
  HTMLRasterBounds rasterBounds = {};
  bool exportAnimations = false;
  std::vector<std::string>* warnings = nullptr;
  HTMLResourceLocator resources{document, options};
  HTMLD2COptions analysisOptions = options;
  std::optional<d2c::Converter> converter = {};
  std::vector<Frame> frames = {};
  const d2c::D2CNode* prepared = nullptr;

  bool open(bool single) {
    if (error) error->clear();
    if (report) *report = {};
    if (!CheckOutputViewExportSupport(document, "HTML", error)) return false;
    if (!std::isfinite(rasterBounds.minimumScale) || rasterBounds.minimumScale < 0)
      return Fail(error, "minimumScale must be finite and nonnegative");
    if (!std::isfinite(options.iconMax) || options.iconMax <= 0)
      return Fail(error, "iconMax must be positive and finite");
    static const std::regex scope("[A-Za-z_][A-Za-z0-9_-]*");
    if (!options.scopeId.empty() && !std::regex_match(options.scopeId, scope))
      return Fail(error, "invalid D2C scopeId");
    static const std::regex cssURL(R"re(https?://[^\s<>"']+)re");
    if (!options.fontCSS.empty() && !std::regex_match(options.fontCSS, cssURL))
      return Fail(error, "fontCSS must be an HTTP(S) stylesheet URL");
    resources.prepare(options.graphics == HTMLGraphicsMode::Handoff);
    if (!document.isLayoutApplied()) document.applyLayout();
    if (!document.isLayoutApplied()) return Fail(error, "document layout failed");
    if (document.hasUnresolvedImports())
      return Fail(error, "unresolved import directive, run 'pagx resolve' first");
    bool select = options.artboards || options.frameIndex || !options.frameName.empty();
    if (select || options.sourceMap || options.layout == HTMLLayoutMode::Infer ||
        options.semantics || options.controls || options.cullOccluded ||
        options.graphics == HTMLGraphicsMode::Handoff) {
      if (options.graphics == HTMLGraphicsMode::Render && options.text != HTMLTextMode::Preserve)
        analysisOptions.cullOccluded = false;
      converter.emplace(document, analysisOptions, rasterBounds.minimumScale);
    }
    if (select) {
      frames = converter->frames(error);
    } else {
      if (converter && !converter->validatePaths(nullptr, error)) return false;
      frames.push_back({nullptr, "page", {0, 0, document.width, document.height}, 1});
    }
    if (report && converter) {
      report->positioningConflicts = converter->conflicts;
    }
    if (frames.empty()) return false;
    if (single && frames.size() > 1) {
      std::string message = "select one D2C frame by name or one-based index:";
      for (auto& f : frames) message += " " + std::to_string(f.index) + "='" + f.name + "'";
      return Fail(error, message);
    }
    return true;
  }
  std::string render(const Frame& f, HTMLOutputMode mode, HTMLWriterContext& ctx,
                     HTMLD2CFrameReport& stats) {
    ctx.resources = &resources;
    ctx.warnings = warnings;
    ctx.report = report ? &stats : nullptr;
    auto drawing =
        converter && options.graphics == HTMLGraphicsMode::Render ? converter->drawingFrame(f) : f;
    if (converter) {
      converter->selectPage(drawing.layer);
    }
    // Shared paints can be referenced by multiple pages. Report binding issues once.
    if (report && report->frames.empty() && options.colorBindings) {
      for (auto& node : document.nodes) {
        if (node->customData.empty()) continue;
        if (node->customData.count("css-color") && !d2c::ColorBinding::Read(node.get())) {
          stats.diagnostics.push_back("invalid data-css-color on document node " + node->id);
        } else if (auto it = node->customData.find("css-color-unresolved");
                   it != node->customData.end() && !node->customData.count("css-color")) {
          const auto* reason = it->second == "name" ? "name" : "variable";
          stats.diagnostics.push_back(std::string("unresolved data-css-color (") + reason +
                                      ") on document node " + node->id);
        }
      }
    }
    stats.name = f.name;
    stats.sourceId = f.layer ? f.layer->id : "";
    stats.width = f.bounds.width;
    stats.height = f.bounds.height;
    auto html = BuildHTML(document, drawing, mode, options, ctx, converter ? &*converter : nullptr,
                          stats, exportAnimations, error, prepared);
    if (report && converter) {
      const auto& notes = converter->coverageDiagnostics();
      stats.diagnostics.insert(stats.diagnostics.begin(), notes.begin(), notes.end());
    }
    if (!ctx.resourceError.empty()) {
      Fail(error, ctx.resourceError);
      return {};
    }
    return html;
  }
  void completed(HTMLD2CFrameReport stats) {
    if (report) {
      if (converter) report->occluded += converter->occludedCount();
      report->frames.push_back(std::move(stats));
    }
  }
};
bool DiskContext(HTMLWriterContext& ctx, fs::path dir, std::string* error) {
  if (!dir.is_absolute()) return Fail(error, "resourceDir must be an absolute directory path");
  dir = dir.lexically_normal();
  if (dir.filename().empty()) dir = dir.parent_path();
  if (dir.filename().empty())
    return Fail(error, "resourceDir needs a directory basename for relative URLs");
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec)
    return Fail(error, "unable to create resource directory " + dir.string() + ": " + ec.message());
  ctx.staticImgDir = dir.string();
  ctx.staticImgUrlPrefix = URLSegment(dir.filename().string()) + "/";
  return true;
}
std::string Filename(std::string value) {
  for (char& c : value)
    if (static_cast<unsigned char>(c) < 32 ||
        std::string("/\\:*?\"<>|").find(c) != std::string::npos)
      c = '-';
  auto end = value.find_last_not_of(" .-");
  if (end == std::string::npos) return "frame";
  value.erase(end + 1);
  value.erase(0, value.find_first_not_of(" .-"));
  return value;
}
std::vector<fs::path> Destinations(const fs::path& requested, const std::vector<Frame>& frames) {
  if (frames.size() == 1) return {requested};
  std::set<std::string> claimed;
  std::vector<fs::path> paths;
  for (auto& f : frames) {
    auto stem = requested.stem().string() + "-" + Filename(f.name);
    auto name = stem;
    for (size_t i = 2;; ++i) {
      auto key = name;
      for (auto& c : key)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      if (claimed.insert(key).second) break;
      name = stem + "-" + std::to_string(i);
    }
    paths.push_back(requested.parent_path() / (name + ".html"));
  }
  return paths;
}

static bool PreserveResourceEntries(const fs::path& previous, const fs::path& staged,
                                    std::error_code& error) {
  fs::directory_iterator entries(previous, error);
  if (error) {
    return false;
  }
  const fs::directory_iterator end = {};
  while (entries != end) {
    const auto source = entries->path();
    const auto destination = staged / source.filename();
    const auto sourceStatus = entries->symlink_status(error);
    if (error) {
      return false;
    }
    const auto destinationStatus = fs::symlink_status(destination, error);
    if (error == std::errc::no_such_file_or_directory) {
      error.clear();
    } else if (error) {
      return false;
    }
    if (!fs::exists(destinationStatus)) {
      fs::copy(source, destination, fs::copy_options::recursive | fs::copy_options::copy_symlinks,
               error);
      if (error) {
        return false;
      }
    } else if (fs::is_directory(sourceStatus) && fs::is_directory(destinationStatus) &&
               !PreserveResourceEntries(source, destination, error)) {
      return false;
    }
    entries.increment(error);
    if (error) {
      return false;
    }
  }
  return true;
}

bool WritePage(Session& session, const Frame& frame, const fs::path& filePath,
               HTMLD2CFrameReport& stats) {
  auto* errorMsg = session.error;
  auto parentDir = filePath.parent_path();
  auto resourceDir = parentDir / filePath.stem();
  if (resourceDir == filePath) resourceDir += ".assets";
  auto stem = resourceDir.filename().string();
  std::error_code ec;
  fs::create_directories(parentDir, ec);
  if (ec) return Fail(errorMsg, "failed to create directory: " + parentDir.string());

  // The export writes fonts and rasterized assets while it builds the markup, and it can still fail
  // afterwards (a channel the animation writer cannot express). Staging the assets keeps such a
  // failure from leaving a half-written resource folder next to the previous html, and from
  // overwriting that folder's contents before the new html exists. The staging directory is a
  // sibling of the final one, so moving it into place never crosses a filesystem.
  auto stagingDir = parentDir / (stem + ".tmp");
  auto backupDir = parentDir / (stem + ".bak");
  auto htmlStaging = parentDir / (stem + ".html.tmp");
  // These three names belong to this export only while it runs. Something already sitting there was
  // not produced by us, so removing it would delete a stranger's file; refusing is the safe answer.
  for (const auto& reserved : {stagingDir, backupDir, htmlStaging}) {
    auto status = fs::symlink_status(reserved, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) return Fail(errorMsg, ec.message());
    ec.clear();
    if (fs::exists(status) || reserved == filePath) {
      if (errorMsg) {
        *errorMsg = "refusing to overwrite an existing path: " + reserved.string();
      }
      return false;
    }
  }

  // ToFile always produces a full HTML document (standalone file needs DOCTYPE). The markup has to
  // reference the final directory name, not the staging one.
  HTMLWriterContext ctx;
  ctx.staticImgDir = stagingDir.string();
  ctx.staticImgUrlPrefix = URLSegment(stem) + "/";
  auto html = session.render(frame, HTMLOutputMode::FullDocument, ctx, stats);
  if (html.empty()) {
    fs::remove_all(stagingDir, ec);
    if (errorMsg && errorMsg->empty()) {
      *errorMsg = "document produced no HTML output.";
    }
    return false;
  }
  {
    // The previous html stays untouched until this one is complete: writing straight to `filePath`
    // truncated it first, so a failure in the middle left the caller with neither version.
    std::ofstream file(htmlStaging, std::ios::binary);
    if (!file) {
      std::error_code cleanupEc = {};
      fs::remove_all(stagingDir, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to write file: " + htmlStaging.string();
      }
      return false;
    }
    file.write(html.data(), static_cast<std::streamsize>(html.size()));
    file.flush();
    if (!file.good()) {
      file.close();
      std::error_code cleanupEc = {};
      fs::remove(htmlStaging, cleanupEc);
      fs::remove_all(stagingDir, cleanupEc);
      if (errorMsg) {
        *errorMsg = "write error after opening file: " + htmlStaging.string();
      }
      return false;
    }
  }

  // A document that wrote no assets leaves no staging directory: keep whatever the previous export
  // produced rather than creating an empty folder or deleting a folder this export never filled.
  if (!fs::exists(stagingDir)) {
    std::error_code publishEc = {};
    fs::rename(htmlStaging, filePath, publishEc);
    if (publishEc) {
      std::error_code cleanupEc = {};
      fs::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to move the html into place: " + publishEc.message();
      }
      return false;
    }
    return true;
  }
  // Move the staged assets into place, keeping the previous folder until the new one is there.
  const bool hadResources = fs::exists(resourceDir);
  if (hadResources) {
    // The directory is shared with whatever else the caller keeps there: this export only owns the
    // files it just staged. Carrying the rest over keeps a `keep.txt` the user put beside the assets
    // from disappearing because a new export happened.
    std::error_code mergeEc = {};
    if (!PreserveResourceEntries(resourceDir, stagingDir, mergeEc)) {
      std::error_code cleanupEc = {};
      fs::remove_all(stagingDir, cleanupEc);
      fs::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to preserve existing resources: " + mergeEc.message();
      }
      return false;
    }
    fs::rename(resourceDir, backupDir, ec);
    if (ec) {
      std::error_code cleanupEc = {};
      fs::remove_all(stagingDir, cleanupEc);
      fs::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to replace the resource directory: " + ec.message();
      }
      return false;
    }
  }
  fs::rename(stagingDir, resourceDir, ec);
  if (ec) {
    std::error_code restoreEc = {};
    if (hadResources) {
      fs::rename(backupDir, resourceDir, restoreEc);
    }
    std::error_code cleanupEc = {};
    fs::remove_all(stagingDir, cleanupEc);
    fs::remove(htmlStaging, cleanupEc);
    if (errorMsg) {
      *errorMsg = "failed to move the resource directory into place: " + ec.message();
    }
    return false;
  }
  // The markup is published last: until this point the previous html and its assets were both intact,
  // so a failure here can put that pair back instead of leaving a new html next to old resources.
  {
    std::error_code publishEc = {};
    fs::rename(htmlStaging, filePath, publishEc);
    if (publishEc) {
      std::error_code restoreEc = {};
      fs::remove_all(resourceDir, restoreEc);
      if (hadResources) {
        fs::rename(backupDir, resourceDir, restoreEc);
      }
      std::error_code cleanupEc = {};
      fs::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to move the html into place: " + publishEc.message();
      }
      return false;
    }
  }
  if (hadResources) {
    std::error_code backupEc = {};
    fs::remove_all(backupDir, backupEc);
  }
  return true;
}

}  // namespace
// A page and each of its disk resources become visible only after a complete write.
bool Publish(const fs::path& path, std::string_view content, std::string* error) {
  std::error_code ec;
  fs::path stage;
  for (size_t i = 0;; ++i) {
    stage = path.parent_path() / (".pagx-stage-" + std::to_string(i));
    if (fs::create_directory(stage, ec)) break;
    if (ec) return Fail(error, "cannot stage " + path.string() + ": " + ec.message());
  }
  auto temp = stage / "content";
  std::ofstream out(temp, std::ios::binary);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.close();
  bool ok = out.good();
  if (ok) {
    fs::rename(temp, path, ec);
    ok = !ec;
  }
  if (!ok) Fail(error, "could not publish " + path.string() + (ec ? ": " + ec.message() : ""));
  fs::remove(temp, ec);
  fs::remove(stage, ec);
  return ok;
}

static std::string RenderHTML(Session& session, const std::string& dir, HTMLOutputMode mode) {
  if (!session.open(true)) return {};
  HTMLWriterContext ctx;
  if (!DiskContext(ctx, dir, session.error)) return {};
  HTMLD2CFrameReport stats;
  auto html = session.render(session.frames.front(), mode, ctx, stats);
  if (!html.empty()) session.completed(std::move(stats));
  return html;
}

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& dir, HTMLOutputMode mode,
                                 const HTMLExportRequest& options, HTMLD2CReport* report,
                                 std::string* error) {
  return ToHTML(doc, dir, mode, options, {}, report, error);
}
std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& dir, HTMLOutputMode mode,
                                 const HTMLExportRequest& options, const HTMLRasterBounds& bounds,
                                 HTMLD2CReport* report, std::string* error) {
  Session session{doc, options, report, error, bounds};
  return RenderHTML(session, dir, mode);
}

static bool WriteFiles(PAGXDocument& doc, const std::string& filePath,
                       const HTMLExportRequest& options, std::vector<std::string>* writtenFiles,
                       HTMLD2CReport* report, std::string* error, bool single,
                       const HTMLRasterBounds& bounds = {}, bool exportAnimations = false,
                       std::vector<std::string>* warnings = nullptr) {
  if (writtenFiles) writtenFiles->clear();
  Session session{doc, options, report, error, bounds, exportAnimations, warnings};
  if (!session.open(single)) return false;
  fs::path requested(filePath);
  if (requested.stem().empty() || requested.stem() == "." || requested.stem() == "..")
    return Fail(error, "output needs a filename");
  auto paths = Destinations(requested, session.frames);
  for (size_t i = 0; i < paths.size(); ++i) {
    std::error_code ec;
    auto dst = fs::absolute(paths[i], ec);
    if (ec) return Fail(error, ec.message());
    HTMLD2CFrameReport stats;
    if (!WritePage(session, session.frames[i], dst, stats)) return false;
    session.completed(std::move(stats));
    if (writtenFiles) writtenFiles->push_back(paths[i].string());
  }
  return true;
}

static std::shared_ptr<Data> RenderData(Session& session, HTMLD2CFrameReport stats = {}) {
#if defined(PAG_BUILD_HTML) || defined(PAG_BUILD_PPT)
  auto* error = session.error;
  if (!session.prepared && !session.open(true)) return nullptr;
  MemZipWriter zip;
  HTMLWriterContext ctx;
  ctx.zipWriter = &zip;
  ctx.staticImgUrlPrefix = "assets/";
  auto html = session.render(session.frames.front(), HTMLOutputMode::FullDocument, ctx, stats);
  if (!ctx.zipWriteError.empty()) {
    Fail(error, "failed to write resource into archive: " + ctx.zipWriteError);
    return nullptr;
  }
  if (html.empty() || !zip.write("index.html", html.data(), html.size(), error)) return nullptr;
  auto data = zip.finish(error);
  if (data) session.completed(std::move(stats));
  return data;
#else
  (void)stats;
  if (session.report) *session.report = {};
  Fail(session.error, "HTML ZIP export requires PAG_BUILD_HTML or PAG_BUILD_PPT");
  return nullptr;
#endif
}

std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& doc, const HTMLExportRequest& options,
                                           HTMLD2CReport* report, std::string* error) {
  return ToData(doc, options, {}, report, error);
}
std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& doc, const HTMLExportRequest& options,
                                           const HTMLRasterBounds& bounds, HTMLD2CReport* report,
                                           std::string* error) {
  Session session{doc, options, report, error, bounds};
  return RenderData(session);
}

namespace {
bool ValidBounds(const Rect& rect) {
  return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
         std::isfinite(rect.height) && rect.width > 0 && rect.height > 0;
}

class PreparedPage final : public HTMLD2CPage {
 public:
  PreparedPage(PAGXDocument& document, const HTMLD2COptions& options)
      : request(HTMLExportRequest::D2C(options)), session{document, request, &analysis, nullptr} {
    request.artboards = false;
  }

  bool prepare(std::string* error) {
    session.error = error;
    if (!session.open(true)) return false;
    tree = session.converter->buildPage(session.frames.front(), stats);
    session.prepared = &tree;
    return collect(tree, error);
  }

  const std::vector<Asset>& assets() const override {
    return inputs;
  }

  std::shared_ptr<Data> toData(const std::vector<Raster>& rasters, HTMLD2CReport* report,
                               std::string* error) override {
    if (report) *report = {};
    if (error) error->clear();
    if (rasters.size() != slots.size()) {
      Fail(error, "D2C raster count does not match the prepared page");
      return nullptr;
    }
    for (size_t i = 0; i < slots.size(); ++i) {
      auto& raster = rasters[i];
      auto mime = raster.png ? DetectImageMime(raster.png->bytes(), raster.png->size()) : nullptr;
      if (!mime || std::string_view(mime) != "image/png" || !ValidBounds(raster.bounds)) {
        Fail(error, "invalid D2C raster for " + slots[i]->sourceId);
        return nullptr;
      }
    }
    analysis.frames.clear();
    analysis.occluded = 0;
    session.error = error;
    for (size_t i = 0; i < slots.size(); ++i) slots[i]->raster = &rasters[i];
    auto data = RenderData(session, stats);
    for (auto* slot : slots) slot->raster = nullptr;
    if (data && analysis.frames.front().placeholders != 0) {
      Fail(error, "D2C page has unresolved images");
      return nullptr;
    }
    if (report) *report = analysis;
    return data;
  }

 private:
  bool collect(d2c::D2CNode& node, std::string* error) {
    if (node.kind == d2c::Kind::Placeholder && !node.svg) {
      if (node.useImageAsset && node.image && session.resources.imageBytes(node.image, error)) {
        return true;
      }
      if (error && !error->empty()) return false;
      if (!node.paintLayer || !ValidBounds(node.assetBounds))
        return Fail(error, "invalid D2C paint scope " + node.sourceId);
      inputs.push_back({node.paintLayer, node.source, node.instances, node.assetBounds});
      slots.push_back(&node);
    }
    for (auto& child : node.children)
      if (!collect(child, error)) return false;
    return true;
  }

  HTMLExportRequest request;
  HTMLD2CReport analysis;
  Session session;
  HTMLD2CFrameReport stats;
  d2c::D2CNode tree;
  std::vector<Asset> inputs;
  std::vector<d2c::D2CNode*> slots;
};
}  // namespace

std::unique_ptr<HTMLD2CPage> HTMLD2CPage::Prepare(PAGXDocument& document,
                                                  const HTMLD2COptions& options,
                                                  std::string* error) {
  auto page = std::make_unique<PreparedPage>(document, options);
  if (!page->prepare(error)) return nullptr;
  return page;
}

HTMLExportRequest HTMLExportRequest::D2C(const HTMLD2COptions& options) {
  HTMLExportRequest request;
  static_cast<HTMLD2COptions&>(request) = options;
  request.graphics = HTMLGraphicsMode::Handoff;
  request.layout = HTMLLayoutMode::Infer;
  request.text = HTMLTextMode::Authored;
  request.semantics = request.controls = request.colorBindings = true;
  request.artboards = true;
  request.sourceMap = true;
  return request;
}

bool HTMLExporter::ToFile(PAGXDocument& doc, const std::string& path,
                          const HTMLExportRequest& request, HTMLD2CReport* report,
                          std::string* error) {
  return WriteFiles(doc, path, request, nullptr, report, error, true);
}

bool HTMLExporter::ToFiles(PAGXDocument& doc, const std::string& path,
                           const HTMLExportRequest& request, std::vector<std::string>* written,
                           HTMLD2CReport* report, std::string* error) {
  return WriteFiles(doc, path, request, written, report, error, false);
}

bool HTMLExporter::ToFiles(PAGXDocument& doc, const std::string& path,
                           const HTMLExportRequest& request, const HTMLRasterBounds& bounds,
                           std::vector<std::string>* written, HTMLD2CReport* report,
                           std::string* error) {
  return WriteFiles(doc, path, request, written, report, error, false, bounds);
}

bool HTMLExporter::ToFiles(PAGXDocument& doc, const std::string& path,
                           const HTMLExportRequest& request, const HTMLRasterBounds& bounds,
                           bool exportAnimations, std::vector<std::string>* written,
                           HTMLD2CReport* report, std::string* error,
                           std::vector<std::string>* warnings) {
  return WriteFiles(doc, path, request, written, report, error, false, bounds, exportAnimations,
                    warnings);
}

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& resourceDir,
                                 HTMLOutputMode mode, const Options& options, std::string* errorMsg,
                                 std::vector<std::string>* warnings) {
  return ToHTML(doc, resourceDir, mode, options, false, errorMsg, warnings);
}

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& resourceDir,
                                 HTMLOutputMode mode, const Options& options, bool exportAnimations,
                                 std::string* errorMsg, std::vector<std::string>* warnings) {
  HTMLExportRequest request;
  request.rendering = NormalizeHTMLExportOptions(options);
  Session session{doc, request, nullptr, errorMsg, {}, exportAnimations, warnings};
  return RenderHTML(session, resourceDir, mode);
}

bool HTMLExporter::ToFile(PAGXDocument& document, const std::string& filePath,
                          const Options& options, std::string* errorMsg,
                          std::vector<std::string>* warnings) {
  return ToFile(document, filePath, options, false, errorMsg, warnings);
}

bool HTMLExporter::ToFile(PAGXDocument& document, const std::string& filePath,
                          const Options& options, bool exportAnimations, std::string* errorMsg,
                          std::vector<std::string>* warnings) {
  HTMLExportRequest request;
  request.rendering = NormalizeHTMLExportOptions(options);
  return WriteFiles(document, filePath, request, nullptr, nullptr, errorMsg, true, {},
                    exportAnimations, warnings);
}

std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& document, const Options& options,
                                           std::string* errorMsg,
                                           std::vector<std::string>* warnings) {
  return ToData(document, options, false, errorMsg, warnings);
}

std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& document, const Options& options,
                                           bool exportAnimations, std::string* errorMsg,
                                           std::vector<std::string>* warnings) {
  HTMLExportRequest request;
  request.rendering = NormalizeHTMLExportOptions(options);
  Session session{document, request, nullptr, errorMsg, {}, exportAnimations, warnings};
  return RenderData(session);
}

std::string HTMLExporter::ToD2CHTML(PAGXDocument& doc, const std::string& dir, HTMLOutputMode mode,
                                    const HTMLD2COptions& options, HTMLD2CReport* report,
                                    std::string* error) {
  return ToHTML(doc, dir, mode, HTMLExportRequest::D2C(options), report, error);
}

bool HTMLExporter::ToD2CFiles(PAGXDocument& doc, const std::string& path,
                              const HTMLD2COptions& options, std::vector<std::string>* written,
                              HTMLD2CReport* report, std::string* error) {
  return ToFiles(doc, path, HTMLExportRequest::D2C(options), written, report, error);
}

std::shared_ptr<Data> HTMLExporter::ToD2CData(PAGXDocument& doc, const HTMLD2COptions& options,
                                              HTMLD2CReport* report, std::string* error) {
  return ToData(doc, HTMLExportRequest::D2C(options), report, error);
}
}  // namespace pagx
