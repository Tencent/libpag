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

#pragma once

#include <memory>
#include <string>
#include "pagx/HTMLD2COptions.h"
#include "pagx/PAGXDocument.h"
#include "pagx/types/Data.h"

namespace pagx {

/**
 * Controls whether ToHTML produces a fragment or a complete HTML document.
 */
enum class HTMLOutputMode {
  /// Return only the inner HTML fragment (for embedding into an existing page).
  Fragment,
  /// Return a complete HTML document with <!DOCTYPE html>, <html>, <head>, and <body> tags.
  FullDocument,
};

/**
 * Export options for HTMLExporter.
 *
 * Existing clients pass this struct by reference. Keep its layout stable and expose additional
 * HTML features through HTMLExportRequest.
 */
struct HTMLExportOptions {
  /**
   * Oversampling factor applied when rasterizing static images. The exporter sizes the
   * resulting PNG at `ceil(cssSize * rasterScale)` physical pixels while the HTML still
   * references it at the original CSS size, so high-DPI screens can use the extra pixels
   * for crisper rendering. The default is 2 (i.e. @2x assets), matching the typical
   * browser comparison output. This is unrelated to the runtime device pixel ratio — it
   * is a build-time decision baked into the PNG and cannot adapt to the viewer's display.
   * Valid range: (0, 4]. Values outside this range are clamped.
   */
  float rasterScale = 2.0f;

  /**
   * When true, all inline `style="..."` attributes are consolidated into a
   * single internal stylesheet placed in the document <head>, and elements
   * reference styles via generated class names with semantic prefixes derived
   * from element tag names (e.g., `.blend0`, `.layer1`, `.text2`, `.bg3`).
   * This typically reduces HTML size by 10-25% for documents with repeated
   * style declarations. When false, every style remains inline.
   *
   * The document's <body> `style` attribute is always kept inline because it
   * is unique per document and gains nothing from extraction.
   *
   * The default is true.
   */
  bool extractStyleSheet = true;
};

enum class HTMLLayoutMode { Source, Infer };
enum class HTMLTextMode { Preserve, Editable, Authored };
enum class HTMLGraphicsMode { Render, Handoff };

/**
 * Optional host guarantees for responsive D2C output. A positive minimumScale is a lower
 * bound on raster pixels per design unit on both axes at every supported scale, including
 * embedding, zoom and device pixel ratio. Leave it at zero for unconstrained pages.
 */
struct HTMLRasterBounds {
  float minimumScale = 0;
};

/** A composable HTML request. The original Options and HTMLD2COptions retain their ABI. */
struct HTMLExportRequest : HTMLD2COptions {
  HTMLExportOptions rendering = {};
  HTMLGraphicsMode graphics = HTMLGraphicsMode::Render;
  HTMLLayoutMode layout = HTMLLayoutMode::Source;
  HTMLTextMode text = HTMLTextMode::Preserve;
  bool semantics = false;
  bool controls = false;
  bool colorBindings = false;
  bool artboards = false;
  bool sourceMap = false;

  HTMLExportRequest() {
    fit = HTMLD2CFit::None;
    cullOccluded = false;
  }

  static HTMLExportRequest D2C(const HTMLD2COptions& options = {});
};

/**
 * HTMLExporter converts a PAGXDocument into HTML/CSS/SVG format.
 * The output is a standalone HTML fragment that renders the PAGX content visually
 * equivalent to the native PAGX renderer in modern browsers.
 * Non-zero shadow-style spread is currently omitted with a warning on stderr.
 * GPU locking: callers must not hold the same GPU device's context lock while calling export
 * methods. The exporter acquires and releases device locks internally when rasterizing assets.
 */
class HTMLExporter {
 public:
  using Options = HTMLExportOptions;

  /**
   * Exports a PAGXDocument to an HTML string. The output is a standalone HTML fragment containing
   * CSS styles and SVG elements that visually reproduce the PAGX content in modern browsers.
   *
   * Resource directory contract: `resourceDir` is a mandatory absolute directory path where the
   * exporter writes auxiliary image files. Two kinds of files land there:
   *   1. PNGs rasterized from shapes whose color sources CSS cannot express natively
   *      (DiamondGradient, tiled ImagePattern, PlusDarker backdrops).
   *   2. Copies of external image files referenced by Image resources via `filePath`.
   * The exporter creates the directory if it does not exist. The generated HTML references these
   * assets via a relative URL whose prefix is the basename of `resourceDir` followed by `/`
   * (e.g. `resourceDir = "/tmp/abc"` produces `<img src="abc/dgc0.png">`). Callers must write
   * the returned HTML string to a file located in `resourceDir`'s parent directory for those
   * relative URLs to resolve; ToFile enforces this layout automatically.
   *
   * Passing an empty `resourceDir` is treated as a usage error: the exporter logs an error to
   * stderr and returns an empty string. Use ToFile if you want resource-directory derivation
   * handled for you.
   *
   * Precondition: the exporter reads layout-resolved geometry (positions, sizes, text runs)
   * produced by PAGXDocument::applyLayout. If `document.isLayoutApplied()` returns false when
   * ToHTML is called, the exporter automatically calls `document.applyLayout()` before
   * proceeding — matching the behavior of SVGExporter and PPTExporter.
   *
   * Thread safety: this is a stateless static method and may be called concurrently from
   * multiple threads, provided that each thread passes a distinct document (or a document that
   * is guaranteed not to be mutated for the duration of the call) and a distinct resourceDir
   * (so that concurrent writers do not race on the same filesystem location).
   *
   * Failure semantics: returns an empty string on internal failure, when the document has no
   * visible content, or when `resourceDir` is empty. If `errorMsg` is not null, a human-readable
   * description of the failure is written to `*errorMsg`.
   *
   * Ownership: `document` is passed by non-const reference so the exporter can call applyLayout
   * if needed, but the exporter does not retain any pointer or reference to the document or its
   * internal nodes beyond the duration of this call.
   *
   * @param document The PAGX document to export. Layout is applied automatically if needed.
   * @param resourceDir Absolute directory path for auxiliary PNGs and copied images. Must not
   *                    be empty.
   * @param mode Controls whether the output is a bare HTML fragment or a complete document.
   * @param options Export options controlling output formatting.
   * @param errorMsg Optional pointer to receive a human-readable error description on failure.
   * @return The generated HTML string, or an empty string on failure.
   */
  static std::string ToHTML(PAGXDocument& document, const std::string& resourceDir,
                            HTMLOutputMode mode = HTMLOutputMode::Fragment,
                            const Options& options = {}, std::string* errorMsg = nullptr);

  /**
   * Exports a PAGXDocument to an HTML file. Creates parent directories if they do not exist.
   *
   * Implementation note: this method derives the resource directory automatically as
   * `parent_path(filePath) / stem(filePath)` — i.e. a sibling directory of the HTML file whose
   * name matches the HTML file's stem. For example, `filePath = "/tmp/abc.html"` writes
   * auxiliary assets to `/tmp/abc/` and the HTML references them via `<img src="abc/...">`.
   * Internally this method calls ToHTML with the derived resource directory and writes the
   * resulting string to disk.
   *
   * File handling: the output file is opened with std::ios::binary and truncated; if a file
   * already exists at `filePath` it is overwritten without prompting. `filePath` is used
   * verbatim — the library does not validate, sanitise, or restrict it, so protecting against
   * path traversal and ensuring the location is writable are the caller's responsibility.
   *
   * Precondition, thread safety, failure semantics, and document ownership follow the same
   * rules as ToHTML; see that method for details.
   *
   * @param document The PAGX document to export. Layout is applied automatically if needed.
   * @param filePath The output file path, used verbatim (no validation performed by the
   *                 library).
   * @param options Export options controlling output formatting.
   * @param errorMsg Optional pointer to receive a human-readable error description on failure.
   * @return True on success, false if the file could not be written or the document has no
   *         content.
   */
  static bool ToFile(PAGXDocument& document, const std::string& filePath,
                     const Options& options = {}, std::string* errorMsg = nullptr);

  /**
   * Exports a PAGXDocument to an in-memory ZIP archive containing a full HTML
   * document at index.html and all auxiliary resources under assets/. The
   * archive is returned as a single buffer without writing any output file;
   * callers decide whether to save it, upload it, or hand it to another layer.
   *
   * Image::data takes precedence (populated via PAGXDocument::loadFileDataMap()).
   * A base64 data URI in filePath is decoded into the archive; other local filePath
   * references are read from disk. References that resolve to neither (e.g. a
   * "hash:" URI whose download is owned by the caller) degrade gracefully: the
   * image is omitted from the archive and the archive stays valid.
   *
   * Returns nullptr when the archive cannot be produced. If errorMsg is non-null,
   * a human-readable description is written to *errorMsg.
   *
   * @param document The PAGX document to export. Layout is applied automatically
   *                 if needed.
   * @param options Export options controlling output formatting.
   * @param errorMsg Optional pointer to receive a human-readable error
   *                 description on failure.
   * @return The complete HTML ZIP archive as Data, or nullptr on failure.
   */
  static std::shared_ptr<Data> ToData(PAGXDocument& document, const Options& options = {},
                                      std::string* errorMsg = nullptr);

  /// Single-page requests reject ambiguous frame selections. ToFiles publishes matches in scene order.
  static std::string ToHTML(PAGXDocument& document, const std::string& resourceDir,
                            HTMLOutputMode mode, const HTMLExportRequest& request,
                            HTMLD2CReport* report, std::string* errorMsg);
  static bool ToFile(PAGXDocument& document, const std::string& filePath,
                     const HTMLExportRequest& request, HTMLD2CReport* report, std::string* errorMsg);
  static bool ToFiles(PAGXDocument& document, const std::string& filePath,
                      const HTMLExportRequest& request, std::vector<std::string>* writtenFiles,
                      HTMLD2CReport* report, std::string* errorMsg);
  static std::shared_ptr<Data> ToData(PAGXDocument& document, const HTMLExportRequest& request,
                                      HTMLD2CReport* report, std::string* errorMsg);

  /// These overloads keep the original request and report layouts unchanged.
  static std::string ToHTML(PAGXDocument& document, const std::string& resourceDir,
                            HTMLOutputMode mode, const HTMLExportRequest& request,
                            const HTMLRasterBounds& bounds, HTMLD2CReport* report,
                            std::string* errorMsg);
  static bool ToFiles(PAGXDocument& document, const std::string& filePath,
                      const HTMLExportRequest& request, const HTMLRasterBounds& bounds,
                      std::vector<std::string>* writtenFiles, HTMLD2CReport* report,
                      std::string* errorMsg);
  static std::shared_ptr<Data> ToData(PAGXDocument& document, const HTMLExportRequest& request,
                                      const HTMLRasterBounds& bounds, HTMLD2CReport* report,
                                      std::string* errorMsg);

  /// Generates editable, responsive HTML for one design frame. resourceDir must be absolute.
  static std::string ToD2CHTML(PAGXDocument& document, const std::string& resourceDir,
                               HTMLOutputMode mode = HTMLOutputMode::Fragment,
                               const HTMLD2COptions& options = {}, HTMLD2CReport* report = nullptr,
                               std::string* errorMsg = nullptr);

  /// Writes one document per matching frame. writtenFiles receives completed pages in scene order,
  /// including pages already published when a later frame fails.
  static bool ToD2CFiles(PAGXDocument& document, const std::string& filePath,
                         const HTMLD2COptions& options = {},
                         std::vector<std::string>* writtenFiles = nullptr,
                         HTMLD2CReport* report = nullptr, std::string* errorMsg = nullptr);

  /// Returns one complete D2C page and its resources as an in-memory ZIP.
  static std::shared_ptr<Data> ToD2CData(PAGXDocument& document, const HTMLD2COptions& options = {},
                                         HTMLD2CReport* report = nullptr,
                                         std::string* errorMsg = nullptr);
};

}  // namespace pagx
