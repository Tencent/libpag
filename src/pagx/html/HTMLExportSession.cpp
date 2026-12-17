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
#include <fstream>
#include <regex>
#include "pagx/html/HTMLPage.h"
#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CColorBinding.h"
#include "pagx/html/d2c/D2CConverter.h"
#if defined(PAG_BUILD_HTML) || defined(PAG_BUILD_PPT)
#include "pagx/utils/MemZipWriter.h"
#endif

namespace pagx {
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
  HTMLResourceLocator resources{document, options};
  HTMLD2COptions analysisOptions = options;
  std::optional<d2c::Converter> converter = {};
  std::vector<Frame> frames = {};

  bool open(bool single) {
    if (error) error->clear();
    if (report) *report = {};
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
    auto html =
        BuildHTML(document, drawing, mode, options, ctx, converter ? &*converter : nullptr, stats);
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

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& dir, HTMLOutputMode mode,
                                 const HTMLExportRequest& options, HTMLD2CReport* report,
                                 std::string* error) {
  return ToHTML(doc, dir, mode, options, {}, report, error);
}
std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& dir, HTMLOutputMode mode,
                                 const HTMLExportRequest& options, const HTMLRasterBounds& bounds,
                                 HTMLD2CReport* report, std::string* error) {
  Session session{doc, options, report, error, bounds};
  if (!session.open(true)) return {};
  HTMLWriterContext ctx;
  if (!DiskContext(ctx, dir, error)) return {};
  HTMLD2CFrameReport stats;
  auto html = session.render(session.frames.front(), mode, ctx, stats);
  if (!html.empty()) session.completed(std::move(stats));
  return html;
}
static bool WriteFiles(PAGXDocument& doc, const std::string& filePath,
                       const HTMLExportRequest& options, std::vector<std::string>* writtenFiles,
                       HTMLD2CReport* report, std::string* error, bool single,
                       const HTMLRasterBounds& bounds = {}) {
  if (writtenFiles) writtenFiles->clear();
  Session session{doc, options, report, error, bounds};
  if (!session.open(single)) return false;
  fs::path requested(filePath);
  if (requested.stem().empty() || requested.filename() == "." || requested.filename() == "..")
    return Fail(error, "output needs a filename");
  auto paths = Destinations(requested, session.frames);
  for (size_t i = 0; i < paths.size(); ++i) {
    std::error_code ec;
    auto dst = fs::absolute(paths[i], ec);
    if (ec) return Fail(error, ec.message());
    auto dir = dst.parent_path() / dst.stem();
    if (dir == dst) dir += ".assets";
    HTMLWriterContext ctx;
    if (!DiskContext(ctx, dir, error)) return false;
    HTMLD2CFrameReport stats;
    auto html = session.render(session.frames[i], HTMLOutputMode::FullDocument, ctx, stats);
    if (html.empty() || !Publish(dst, html, error)) return false;
    session.completed(std::move(stats));
    if (writtenFiles) writtenFiles->push_back(paths[i].string());
  }
  return true;
}
std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& doc, const HTMLExportRequest& options,
                                           HTMLD2CReport* report, std::string* error) {
  return ToData(doc, options, {}, report, error);
}
std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& doc, const HTMLExportRequest& options,
                                           const HTMLRasterBounds& bounds, HTMLD2CReport* report,
                                           std::string* error) {
#if defined(PAG_BUILD_HTML) || defined(PAG_BUILD_PPT)
  Session session{doc, options, report, error, bounds};
  if (!session.open(true)) return nullptr;
  MemZipWriter zip;
  HTMLWriterContext ctx;
  ctx.zipWriter = &zip;
  ctx.staticImgUrlPrefix = "assets/";
  HTMLD2CFrameReport stats;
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
  (void)doc;
  (void)options;
  (void)bounds;
  if (report) *report = {};
  Fail(error, "HTML ZIP export requires PAG_BUILD_HTML or PAG_BUILD_PPT");
  return nullptr;
#endif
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

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& dir, HTMLOutputMode mode,
                                 const Options& options, std::string* error) {
  HTMLExportRequest request;
  request.rendering = options;
  return ToHTML(doc, dir, mode, request, nullptr, error);
}

bool HTMLExporter::ToFile(PAGXDocument& doc, const std::string& path, const Options& options,
                          std::string* error) {
  HTMLExportRequest request;
  request.rendering = options;
  return ToFile(doc, path, request, nullptr, error);
}

std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& doc, const Options& options,
                                           std::string* error) {
  HTMLExportRequest request;
  request.rendering = options;
  return ToData(doc, request, nullptr, error);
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
