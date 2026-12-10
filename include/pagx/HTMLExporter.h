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
#include <vector>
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
 * ABI stability: this struct is part of the public API. Its fields and layout must not change:
 * callers compiled against an older header do not provide storage for new fields, and trailing
 * padding is uninitialized. New options belong in a versioned type paired with new V2 entry points.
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

/**
 * Versioned HTML export options for behavior added after the ABI-stable HTMLExportOptions layout.
 * Keep HTMLExportOptions unchanged so callers compiled against the original header keep the same
 * structure and entry-point symbols. New behavior belongs here rather than in old padding.
 */
struct HTMLExportOptionsV2 {
  /**
   * The ABI-stable base options.
   */
  HTMLExportOptions base = {};

  /**
   * When true, self-contained layers carrying an effective TextureFilter are rasterized through
   * the native tgfx renderer and emitted as PNG-backed <img> elements. This preserves PAGX pixels
   * at the cost of turning the affected layer subtree into an image. Identity filters and layers
   * whose subtree samples the backdrop remain on the HTML approximation path. When false,
   * TextureFilter is emitted as an feTurbulence approximation and a warning is returned. If
   * rasterization is unavailable, the exporter falls back to the approximation and reports why.
   *
   * The default is true, matching SVGExporter and PPTExporter fidelity-first behavior.
   */
  bool bakeUnsupported = true;
};

/**
 * HTMLExporter converts a PAGXDocument into HTML/CSS/SVG format.
 * The output is a standalone HTML fragment intended to reproduce PAGX content in modern browsers,
 * except for the declared fallbacks below. Non-zero shadow-style spread is omitted with a warning.
 * Self-contained effective TextureFilters are rasterized by default; identity filters and
 * backdrop-sampling subtrees use the documented feTurbulence approximation. Setting
 * HTMLExportOptionsV2::bakeUnsupported=false selects that approximation for every TextureFilter
 * and reports warnings. The V2 overloads are named explicitly so existing `{}` calls cannot become
 * ambiguous with the ABI-stable overloads.
 * GPU locking: callers must not hold the same GPU device's context lock while calling export
 * methods. The exporter acquires and releases device locks internally when rasterizing assets.
 */
class HTMLExporter {
 public:
  using Options = HTMLExportOptions;
  using OptionsV2 = HTMLExportOptionsV2;

  /**
   * Exports a PAGXDocument to an HTML string. The output is a standalone HTML fragment containing
   * CSS styles and SVG elements that visually reproduce the PAGX content in modern browsers.
   *
   * Resource directory contract: `resourceDir` is a mandatory absolute directory path where the
   * exporter writes auxiliary assets. The image assets written there are:
   *   1. PNGs rasterized from shapes whose color sources CSS cannot express natively
   *      (DiamondGradient, tiled ImagePattern, PlusDarker backdrops).
   *   2. PNGs rasterized for layers whose TextureFilter requires exact native pixels.
   *   3. Copies of external image files referenced by Image resources via `filePath`.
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
   * An animation that cannot drive one of its targets is reported as a warning and skipped for
   * that contribution; everything else is exported normally and the call never fails for it.
   * Gradient geometry animates only for LinearGradient and RadialGradient; a ConicGradient or
   * DiamondGradient geometry channel is warned about and skipped.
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
   * Same as above, with an explicit switch for the authored animations. Both `options` and
   * `exportAnimations` are mandatory here so that no call site can pick this overload by accident;
   * the overload above always exports a static frame. Animations are off by default across the
   * exporter, mirroring the importer.
   *
   * @param exportAnimations True to turn the document's <Animation> keyframes into CSS `@keyframes`
   *                         rules and inline `animation` declarations, false for a static frame.
   * Other parameters and the return value follow the overload above.
   */
  static std::string ToHTML(PAGXDocument& document, const std::string& resourceDir,
                            HTMLOutputMode mode, const Options& options, bool exportAnimations,
                            std::string* errorMsg = nullptr);

  /**
   * Warning-collecting overloads preserve the original entry-point symbols above. Passing a null
   * warnings pointer logs recoverable warnings to stderr.
   *
   * @param warnings Optional pointer to receive recoverable export warnings in emission order.
   */
  static std::string ToHTML(PAGXDocument& document, const std::string& resourceDir,
                            HTMLOutputMode mode, const Options& options, std::string* errorMsg,
                            std::vector<std::string>* warnings);

  static std::string ToHTML(PAGXDocument& document, const std::string& resourceDir,
                            HTMLOutputMode mode, const Options& options, bool exportAnimations,
                            std::string* errorMsg, std::vector<std::string>* warnings);

  /**
   * Versioned overload. `bakeUnsupported=false` keeps TextureFilter on the HTML approximation path
   * even when no animation requires a live DOM subtree.
   */
  static std::string ToHTMLV2(PAGXDocument& document, const std::string& resourceDir,
                              HTMLOutputMode mode, const OptionsV2& options, bool exportAnimations,
                              std::string* errorMsg = nullptr,
                              std::vector<std::string>* warnings = nullptr);

  /**
   * Exports a PAGXDocument to an HTML file. Creates parent directories if they do not exist.
   *
   * Implementation note: this method derives the resource directory automatically as
   * `parent_path(filePath) / stem(filePath)` — i.e. a sibling directory of the HTML file whose
   * name matches the HTML file's stem. For example, `filePath = "/tmp/abc.html"` writes
   * auxiliary assets to `/tmp/abc/` and the HTML references them via `<img src="abc/...">`.
   *
   * The assets are staged in `<stem>.tmp/` while the document renders and only moved next to the
   * html once it succeeded, so a failed export neither leaves a half-written resource folder nor
   * touches the one the previous export produced.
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
   * Same as above, with the animation switch described by the ToHTML overload that takes it. Both
   * `options` and `exportAnimations` are mandatory here; the overload above always writes a static
   * frame. Other parameters and the return value follow the overload above.
   */
  static bool ToFile(PAGXDocument& document, const std::string& filePath, const Options& options,
                     bool exportAnimations, std::string* errorMsg = nullptr);

  /**
   * Warning-collecting counterparts of ToFile that preserve the original entry-point symbols.
   */
  static bool ToFile(PAGXDocument& document, const std::string& filePath, const Options& options,
                     std::string* errorMsg, std::vector<std::string>* warnings);

  static bool ToFile(PAGXDocument& document, const std::string& filePath, const Options& options,
                     bool exportAnimations, std::string* errorMsg,
                     std::vector<std::string>* warnings);

  /**
   * Versioned counterpart of ToFile using HTMLExportOptionsV2.
   */
  static bool ToFileV2(PAGXDocument& document, const std::string& filePath,
                       const OptionsV2& options, bool exportAnimations,
                       std::string* errorMsg = nullptr,
                       std::vector<std::string>* warnings = nullptr);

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

  /**
   * Same as above, with the animation switch described by the ToHTML overload that takes it. Both
   * `options` and `exportAnimations` are mandatory here; the overload above always packs a static
   * frame. Other parameters and the return value follow the overload above.
   */
  static std::shared_ptr<Data> ToData(PAGXDocument& document, const Options& options,
                                      bool exportAnimations, std::string* errorMsg = nullptr);

  /**
   * Warning-collecting counterparts of ToData that preserve the original entry-point symbols.
   */
  static std::shared_ptr<Data> ToData(PAGXDocument& document, const Options& options,
                                      std::string* errorMsg, std::vector<std::string>* warnings);

  static std::shared_ptr<Data> ToData(PAGXDocument& document, const Options& options,
                                      bool exportAnimations, std::string* errorMsg,
                                      std::vector<std::string>* warnings);

  /**
   * Versioned counterpart of ToData using HTMLExportOptionsV2.
   */
  static std::shared_ptr<Data> ToDataV2(PAGXDocument& document, const OptionsV2& options,
                                        bool exportAnimations, std::string* errorMsg = nullptr,
                                        std::vector<std::string>* warnings = nullptr);
};

}  // namespace pagx
