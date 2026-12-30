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

#include "pagx/HTMLExporter.h"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "pagx/html/HTMLAnimationWriter.h"
#include "pagx/html/HTMLBuilder.h"
#include "pagx/html/HTMLStyleExtractor.h"
#include "pagx/html/HTMLTextureFilterRenderer.h"
#include "pagx/html/HTMLWriter.h"
#if defined(PAG_BUILD_HTML) || defined(PAG_BUILD_PPT)
#include "pagx/utils/MemZipWriter.h"
#endif
#include "pagx/PAGXChannelValidation.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Font.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/Woff2FontGenerator.h"

namespace pagx {

static bool PreserveResourceEntries(const std::filesystem::path& previous,
                                    const std::filesystem::path& staged, std::error_code& error) {
  std::filesystem::directory_iterator entries(previous, error);
  if (error) {
    return false;
  }
  const std::filesystem::directory_iterator end = {};
  while (entries != end) {
    const auto source = entries->path();
    const auto destination = staged / source.filename();
    const auto sourceStatus = entries->symlink_status(error);
    if (error) {
      return false;
    }
    const auto destinationStatus = std::filesystem::symlink_status(destination, error);
    if (error == std::errc::no_such_file_or_directory) {
      error.clear();
    } else if (error) {
      return false;
    }
    if (!std::filesystem::exists(destinationStatus)) {
      std::filesystem::copy(
          source, destination,
          std::filesystem::copy_options::recursive | std::filesystem::copy_options::copy_symlinks,
          error);
      if (error) {
        return false;
      }
    } else if (std::filesystem::is_directory(sourceStatus) &&
               std::filesystem::is_directory(destinationStatus) &&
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

//==============================================================================
// Coordinate rounding
//==============================================================================

// True when `text` carries `token` at `offset`, comparing ASCII case-insensitively: CSS function
// names are case-insensitive, so a hand-edited `URL(...)` must be recognised as a url token too.
static bool MatchesTokenIgnoreCase(const std::string& text, size_t offset, const char* token) {
  for (size_t i = 0; token[i] != '\0'; i++) {
    if (offset + i >= text.size() || std::tolower(static_cast<unsigned char>(text[offset + i])) !=
                                         std::tolower(static_cast<unsigned char>(token[i]))) {
      return false;
    }
  }
  return true;
}

// Copies one `url(...)` token verbatim and advances `i` past it, returning false when `i` is not at
// a url token. A url wraps an opaque payload — an embedded base64 data URI in particular — that the
// coordinate rounding below must never rewrite: a base64 run that happens to spell `<digits>px` (or
// a zero-prefixed length) would otherwise lose its unit or digits, leaving the browser an image it
// cannot decode. A token whose quote or `)` never closes has no end to find, and everything that
// follows it belongs to the payload, so it is copied to the end of the fragment as well.
static bool CopyUrlToken(const std::string& style, size_t& i, std::string& result) {
  constexpr size_t URL_PREFIX_LENGTH = 4;
  if (!MatchesTokenIgnoreCase(style, i, "url(")) {
    return false;
  }
  size_t end = i + URL_PREFIX_LENGTH;
  if (end < style.size() && (style[end] == '\'' || style[end] == '"')) {
    auto closingQuote = style.find(style[end], end + 1);
    if (closingQuote == std::string::npos) {
      result.append(style, i, style.size() - i);
      i = style.size();
      return true;
    }
    end = closingQuote + 1;
  }
  auto closingParen = style.find(')', end);
  if (closingParen == std::string::npos) {
    result.append(style, i, style.size() - i);
    i = style.size();
    return true;
  }
  result.append(style, i, closingParen + 1 - i);
  i = closingParen + 1;
  return true;
}

// Rounds every <number>px in a CSS style fragment to at most two decimal places. Matching on
// the `px` suffix keeps transform matrix components, color channels, rotation angles (deg),
// scale factors, and SVG path data untouched.
static std::string RoundPxInStyle(const std::string& style) {
  std::string result;
  result.reserve(style.size());
  size_t i = 0;
  while (i < style.size()) {
    if (CopyUrlToken(style, i, result)) {
      continue;
    }
    char c = style[i];
    bool isDigitStart = (c >= '0' && c <= '9') || c == '.';
    bool isSignedDigit = (c == '-' || c == '+') && i + 1 < style.size() &&
                         ((style[i + 1] >= '0' && style[i + 1] <= '9') || style[i + 1] == '.');
    if (!isDigitStart && !isSignedDigit) {
      result += c;
      i++;
      continue;
    }

    size_t numStart = i;
    size_t j = i;
    if (style[j] == '-' || style[j] == '+') {
      j++;
    }
    bool sawDigit = false;
    bool sawDot = false;
    while (j < style.size()) {
      char cj = style[j];
      if (cj >= '0' && cj <= '9') {
        sawDigit = true;
        j++;
      } else if (cj == '.' && !sawDot) {
        sawDot = true;
        j++;
      } else {
        break;
      }
    }

    if (!sawDigit || j + 1 >= style.size() || style[j] != 'p' || style[j + 1] != 'x') {
      result += style.substr(numStart, j - numStart);
      i = j;
      continue;
    }
    // A number that is really part of an identifier - `pagx_border0px_0` in an animation name, say -
    // is not a length. Rounding it renamed the rule and the declaration stopped matching the
    // keyframes it was written for.
    if (numStart > 0) {
      const char prev = style[numStart - 1];
      const bool identifierChar = (prev >= '0' && prev <= '9') || (prev >= 'a' && prev <= 'z') ||
                                  (prev >= 'A' && prev <= 'Z') || prev == '_';
      if (identifierChar) {
        result += style.substr(numStart, j + 2 - numStart);
        i = j + 2;
        continue;
      }
    }

    std::string numStr = style.substr(numStart, j - numStart);
    float value = static_cast<float>(std::atof(numStr.c_str()));
    auto rounded = CoordToString(value);
    result += rounded;
    if (rounded != "0") {
      result += "px";
    }
    i = j + 2;
  }
  return result;
}

// Walks the generated HTML, finds every `style="..."` attribute, and applies RoundPxInStyle
// to its contents. Leaves <script> bodies, SVG path data, transform matrix components, and
// every attribute other than style untouched.
static std::string RoundCoordinatesInHTML(const std::string& html) {
  std::string result;
  result.reserve(html.size());
  size_t pos = 0;
  while (pos < html.size()) {
    size_t stylePos = html.find("style=\"", pos);
    if (stylePos == std::string::npos) {
      result += html.substr(pos);
      break;
    }
    result += html.substr(pos, stylePos - pos);
    size_t valueStart = stylePos + 7;
    size_t valueEnd = html.find('"', valueStart);
    if (valueEnd == std::string::npos) {
      result += html.substr(stylePos);
      break;
    }
    std::string styleValue = html.substr(valueStart, valueEnd - valueStart);
    result += "style=\"";
    result += RoundPxInStyle(styleValue);
    result += "\"";
    pos = valueEnd + 1;
  }
  return result;
}

//==============================================================================
// ToHTML / ToFile
//==============================================================================

static std::string WrapAsHTMLDocument(const std::string& fragment, float width, float height) {
  auto w = CssFloatToString(width);
  auto h = CssFloatToString(height);
  std::string bodyStyle = "margin:0;padding:0;width:" + w + "px;height:" + h +
                          "px;overflow:auto;font-family:sans-serif";
  std::string viewportStyle =
      "position:relative;width:" + w + "px;height:" + h + "px;overflow:visible";
  std::string result = "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n";
  result += "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n";
  // Keep the exported document at the composition's original size. Browsers expose the page
  // scrollbars when the viewport is smaller, while the HTML subset parser still sees absolute
  // body/canvas dimensions.
  result += "<style>\n";
  result += "html { margin:0;padding:0;min-width:" + w + "px;min-height:" + h + "px }\n";
  result += "body { " + bodyStyle + " }\n";
  result += "</style>\n</head>\n<body>\n";
  result += "<div data-pagx-viewport style=\"" + viewportStyle + "\">\n";
  result += fragment + "\n</div>\n";
  result += "</body>\n</html>\n";
  return result;
}

namespace {

void CountMaskReferences(const Layer* layer, std::unordered_map<const Layer*, int>* counts,
                         std::unordered_set<const Composition*>* activeCompositions, int depth) {
  if (layer == nullptr || depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  if (layer->mask != nullptr) {
    (*counts)[layer->mask]++;
  }
  for (const auto* child : layer->children) {
    CountMaskReferences(child, counts, activeCompositions, depth + 1);
  }
  auto* composition = layer->composition;
  if (composition != nullptr && activeCompositions->insert(composition).second) {
    for (const auto* compLayer : composition->layers) {
      CountMaskReferences(compLayer, counts, activeCompositions, depth + 1);
    }
    activeCompositions->erase(composition);
  }
}

bool MarkSharedMaskSubtrees(const Layer* layer,
                            const std::unordered_set<const Layer*>& sharedMaskLayers,
                            std::unordered_set<const Layer*>* sharedMaskSubtrees,
                            std::unordered_set<const Composition*>* activeCompositions, int depth) {
  if (layer == nullptr || depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  bool containsSharedMask = layer->mask != nullptr && sharedMaskLayers.count(layer->mask) != 0;
  for (const auto* child : layer->children) {
    containsSharedMask |= MarkSharedMaskSubtrees(child, sharedMaskLayers, sharedMaskSubtrees,
                                                 activeCompositions, depth + 1);
  }
  auto* composition = layer->composition;
  if (composition != nullptr && activeCompositions->insert(composition).second) {
    for (const auto* compLayer : composition->layers) {
      containsSharedMask |= MarkSharedMaskSubtrees(compLayer, sharedMaskLayers, sharedMaskSubtrees,
                                                   activeCompositions, depth + 1);
    }
    activeCompositions->erase(composition);
  }
  if (containsSharedMask) {
    sharedMaskSubtrees->insert(layer);
  }
  return containsSharedMask;
}

void CollectSharedMaskBakeScopes(const PAGXDocument& document, HTMLWriterContext* ctx) {
  if (ctx == nullptr) {
    return;
  }
  std::unordered_map<const Layer*, int> counts = {};
  std::unordered_set<const Composition*> activeCompositions = {};
  for (const auto* layer : document.layers) {
    CountMaskReferences(layer, &counts, &activeCompositions, 0);
  }
  for (const auto& entry : counts) {
    if (entry.second > 1) {
      ctx->sharedMaskLayers.insert(entry.first);
    }
  }
  if (ctx->sharedMaskLayers.empty()) {
    return;
  }
  activeCompositions.clear();
  for (const auto* layer : document.layers) {
    MarkSharedMaskSubtrees(layer, ctx->sharedMaskLayers, &ctx->sharedMaskSubtrees,
                           &activeCompositions, 0);
  }
}

std::string BuildHTML(PAGXDocument& doc, HTMLOutputMode mode, const HTMLExporter::Options& options,
                      bool bakeUnsupported, HTMLWriterContext& ctx, bool exportAnimations,
                      std::string* errorMsg = nullptr) {
  std::vector<std::string> channelErrors = {};
  if (!ValidateNodeChannels(doc, &channelErrors, nullptr)) {
    if (errorMsg != nullptr && !channelErrors.empty()) {
      *errorMsg = channelErrors.front();
    }
    return {};
  }
  if (!doc.isLayoutApplied()) {
    doc.applyLayout();
  }
  if (!doc.isLayoutApplied() || doc.hasUnresolvedImports()) {
    return {};
  }

  HTMLAnimationSession animSession(doc, ctx, exportAnimations);

  // Pre-pass: for every compatible PlusDarker Layer, render a cropped backdrop PNG with the layer
  // temporarily hidden. The resulting base64 data URLs are consumed by writeLayer below to emit an
  // SVG filter (feImage + feComposite arithmetic) that matches tgfx PlusDarker pixel-for-pixel.
  HTMLPlusDarkerRenderer::RenderAll(doc, &ctx, ctx.plusDarkerBackdrops);

  // Pre-pass: build WOFF2 fonts for embedded vector fonts. Each Font resource that contains
  // only vector glyphs (Glyph.path, no Glyph.image) is converted to a minimal OpenType-CFF
  // font compressed as WOFF2. The resulting files are written through ctx.writeResource to the
  // fonts/ directory and registered in ctx.woff2Fonts so writeEmbeddedShapeGlyphs can emit
  // <span> with @font-face instead of SVG <path> elements.
  std::string fontFaceRules;
  for (auto& nodePtr : doc.nodes) {
    if (nodePtr->nodeType() != NodeType::Font) {
      continue;
    }
    auto* font = static_cast<Font*>(nodePtr.get());
    if (font->glyphs.empty() || !font->glyphs[0]) {
      continue;
    }
    // Both vector (path) and bitmap (image) fonts are supported.
    if (!font->glyphs[0]->path && !font->glyphs[0]->image) {
      continue;
    }
    std::string fontId = ctx.nextId("f");
    auto result = BuildWoff2FromFont(font, fontId);
    if (result.woff2Data.empty()) {
      continue;
    }
    std::string filename = "font_" + fontId + ".woff2";
    result.relativeUrl = ctx.staticImgUrlPrefix + "fonts/" + filename;
    std::string error;
    if (!ctx.writeResource("fonts/" + filename, result.woff2Data.data(), result.woff2Data.size(),
                           &error)) {
      // Skip the font so the generated HTML never references a resource that was not written.
      // In ToData mode this also avoids dangling URLs to missing ZIP entries.
      continue;
    }
    fontFaceRules += "@font-face{font-family:'" + EscapeCssFontFamily(result.familyName) +
                     "';src:url('" + result.relativeUrl + "') format('woff2')}\n";
    ctx.woff2Fonts[font] = std::move(result);
  }

  CollectMaskReferenceLayers(doc, &ctx.maskReferenceLayers);
  CollectSharedMaskBakeScopes(doc, &ctx);
  if (ctx.animationsActive) {
    HTMLTextureFilterRenderer::CollectAnimatedTextureLayers(doc, &ctx);
  }
  if (bakeUnsupported) {
    HTMLTextureFilterRenderer::RenderAll(doc, &ctx, ctx.rasterScale, &ctx.bakedTextureLayers);
  }

  HTMLBuilder html(0, 4096);
  HTMLBuilder defs(2, 4096);
  HTMLWriter writer(&defs, &ctx, &doc);

  // Root div
  std::string rootStyle = "position:relative;width:" + CssFloatToString(doc.width) +
                          "px;height:" + CssFloatToString(doc.height) + "px;overflow:hidden";
  html.openTag("div");
  html.addAttr("data-pagx-version", "1.0");
  html.addAttr("style", rootStyle);
  html.closeTagStart();

  // Render layers into body content
  HTMLBuilder body(1, 4096);
  for (auto* layer : doc.layers) {
    // A layer referenced as another layer's mask is a clip shape, not content. Importers keep it
    // visible for downstream consumers, so the visibility check alone cannot skip it.
    if (ctx.maskReferenceLayers.count(layer) != 0) {
      continue;
    }
    writer.writeLayer(body, layer);
  }
  std::string bodyStr = body.release();

  // The SVG defs go in front of the content, as they always have. They are part of the woven string
  // because a filter primitive inside them can carry keyframes (the colour of a <feFlood>), and the
  // weaver resolves its tags from the body it is given.
  {
    std::string defsStr = defs.release();
    if (!defsStr.empty()) {
      HTMLBuilder defsBlock(1, 4096);
      defsBlock.openTag("svg");
      defsBlock.addAttr("style", "position:absolute;width:0;height:0;overflow:hidden");
      defsBlock.closeTagStart();
      defsBlock.openTag("defs");
      defsBlock.closeTagStart();
      defsBlock.addRawContent(defsStr);
      defsBlock.closeTag();  // </defs>
      defsBlock.closeTag();  // </svg>
      bodyStr = defsBlock.release() + bodyStr;
    }
  }

  // Animation CSS is independent of the font rules: keep it in its own buffer and emit it in its
  // own <style> so that changing how fonts are written can never drop the keyframes.
  std::string animationCss;
  if (animSession.isActive()) {
    std::string weaveError;
    animationCss = animSession.emitKeyframesAndWeave(bodyStr, &weaveError);
    if (!weaveError.empty()) {
      if (errorMsg != nullptr) {
        *errorMsg = weaveError;
      }
      return {};
    }
  }

  // Insert @font-face rules for embedded WOFF2 fonts
  if (!fontFaceRules.empty()) {
    html.openTag("style");
    html.closeTagStart();
    html.addRawContent(fontFaceRules);
    html.closeTag();  // </style>
  }

  if (!animationCss.empty()) {
    html.openTag("style");
    html.closeTagStart();
    html.addRawContent(animationCss);
    html.closeTag();  // </style>
  }

  html.addRawContent(bodyStr);

  html.closeTag();  // </div>

  std::string nativeHTML = RoundCoordinatesInHTML(html.release());

  if (options.extractStyleSheet) {
    nativeHTML = HTMLStyleExtractor::Extract(nativeHTML);
  }

  std::string result = nativeHTML;

  if (mode == HTMLOutputMode::FullDocument) {
    result = WrapAsHTMLDocument(result, doc.width, doc.height);
  }

  return result;
}

// Writes the document's assets into `writeDir` and returns the markup that references them under
// `urlPrefix`. The two are separate so a caller can stage the assets somewhere else than where the
// html will finally point.
std::string BuildHTMLForDirectory(PAGXDocument& doc, const std::string& writeDir,
                                  const std::string& urlPrefix, HTMLOutputMode mode,
                                  const HTMLExporter::Options& options, bool exportAnimations,
                                  bool bakeUnsupported, std::string* errorMsg = nullptr,
                                  std::vector<std::string>* warnings = nullptr) {
  HTMLWriterContext ctx;
  ctx.docWidth = doc.width;
  ctx.docHeight = doc.height;
  ctx.staticImgDir = writeDir;
  ctx.staticImgUrlPrefix = urlPrefix;
  ctx.rasterScale = std::clamp(options.rasterScale, 0.01f, 4.0f);
  ctx.warnings = warnings;

  return BuildHTML(doc, mode, options, bakeUnsupported, ctx, exportAnimations, errorMsg);
}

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

}  // namespace

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& resourceDir,
                                 HTMLOutputMode mode, const Options& options, std::string* errorMsg,
                                 std::vector<std::string>* warnings) {
  return ToHTML(doc, resourceDir, mode, options, false, errorMsg, warnings);
}

std::string HTMLExporter::ToHTML(PAGXDocument& doc, const std::string& resourceDir,
                                 HTMLOutputMode mode, const Options& options, bool exportAnimations,
                                 std::string* errorMsg, std::vector<std::string>* warnings) {
  if (!CheckOutputViewExportSupport(doc, "HTML", errorMsg)) {
    return {};
  }
  if (resourceDir.empty()) {
    if (errorMsg) {
      *errorMsg = "resourceDir must not be empty.";
    }
    std::cerr << "HTMLExporter::ToHTML: resourceDir must not be empty. "
                 "Use HTMLExporter::ToFile for automatic resource-directory derivation."
              << std::endl;
    return {};
  }
  if (!std::filesystem::path(resourceDir).is_absolute()) {
    if (errorMsg) {
      *errorMsg = "resourceDir must be an absolute path, got '" + resourceDir + "'.";
    }
    std::cerr << "HTMLExporter::ToHTML: resourceDir must be an absolute path, got '" << resourceDir
              << "'." << std::endl;
    return {};
  }
  // Resolve symlinks to prevent path-traversal attacks via symlinked directories.
  std::error_code canonEc;
  auto canonicalDir = std::filesystem::weakly_canonical(resourceDir, canonEc);
  if (canonEc) {
    if (errorMsg) {
      *errorMsg = "resourceDir path cannot be resolved: " + canonEc.message();
    }
    return {};
  }
  // Derive the URL prefix used by <img src=...> from the resource directory's basename. This
  // assumes the caller will write the returned HTML string to a file located in resourceDir's
  // parent directory (ToFile enforces this layout automatically).
  auto resourceDirPath = std::filesystem::path(resourceDir);
  std::string urlPrefix = resourceDirPath.filename().string();
  if (!urlPrefix.empty()) {
    urlPrefix += '/';
  }

  auto normalized = NormalizeHTMLExportOptions(options);
  return BuildHTMLForDirectory(doc, resourceDir, urlPrefix, mode, normalized, exportAnimations,
                               normalized.bakeUnsupported, errorMsg, warnings);
}

bool HTMLExporter::ToFile(PAGXDocument& document, const std::string& filePath,
                          const Options& options, std::string* errorMsg,
                          std::vector<std::string>* warnings) {
  return ToFile(document, filePath, options, false, errorMsg, warnings);
}

bool HTMLExporter::ToFile(PAGXDocument& document, const std::string& filePath,
                          const Options& options, bool exportAnimations, std::string* errorMsg,
                          std::vector<std::string>* warnings) {
  if (!CheckOutputViewExportSupport(document, "HTML", errorMsg)) {
    return false;
  }
  // Derive the resource directory as a sibling of the HTML file named after its stem:
  // "/tmp/abc.html" → resourceDir = "/tmp/abc".
  auto htmlPath = std::filesystem::absolute(std::filesystem::path(filePath));
  auto stem = htmlPath.stem().string();
  if (stem.empty()) {
    if (errorMsg) {
      *errorMsg = "filePath must have a non-empty stem: " + filePath;
    }
    std::cerr << "HTMLExporter::ToFile: filePath must have a non-empty stem: " << filePath
              << std::endl;
    return false;
  }
  auto parentDir = htmlPath.parent_path();
  auto resourceDir = parentDir / stem;

  if (!parentDir.empty() && !std::filesystem::exists(parentDir)) {
    std::error_code dirEc = {};
    std::filesystem::create_directories(parentDir, dirEc);
    if (dirEc) {
      if (errorMsg) {
        *errorMsg = "failed to create directory: " + parentDir.string();
      }
      return false;
    }
  }

  // The export writes fonts and rasterized assets while it builds the markup, and it can still fail
  // afterwards (a channel the animation writer cannot express). Staging the assets keeps such a
  // failure from leaving a half-written resource folder next to the previous html, and from
  // overwriting that folder's contents before the new html exists. The staging directory is a
  // sibling of the final one, so moving it into place never crosses a filesystem.
  auto stagingDir = parentDir / (stem + ".tmp");
  auto backupDir = parentDir / (stem + ".bak");
  auto htmlStaging = parentDir / (stem + ".html.tmp");
  std::error_code ec = {};
  // These three names belong to this export only while it runs. Something already sitting there was
  // not produced by us, so removing it would delete a stranger's file; refusing is the safe answer.
  for (const auto& reserved : {stagingDir, backupDir, htmlStaging}) {
    if (std::filesystem::exists(reserved)) {
      if (errorMsg) {
        *errorMsg = "refusing to overwrite an existing path: " + reserved.string();
      }
      return false;
    }
  }

  // ToFile always produces a full HTML document (standalone file needs DOCTYPE). The markup has to
  // reference the final directory name, not the staging one.
  auto normalized = NormalizeHTMLExportOptions(options);
  auto html = BuildHTMLForDirectory(document, stagingDir.string(), stem + "/",
                                    HTMLOutputMode::FullDocument, normalized, exportAnimations,
                                    normalized.bakeUnsupported, errorMsg, warnings);
  if (html.empty()) {
    std::filesystem::remove_all(stagingDir, ec);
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
      std::filesystem::remove_all(stagingDir, cleanupEc);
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
      std::filesystem::remove(htmlStaging, cleanupEc);
      std::filesystem::remove_all(stagingDir, cleanupEc);
      if (errorMsg) {
        *errorMsg = "write error after opening file: " + htmlStaging.string();
      }
      return false;
    }
  }

  // A document that wrote no assets leaves no staging directory: keep whatever the previous export
  // produced rather than creating an empty folder or deleting a folder this export never filled.
  if (!std::filesystem::exists(stagingDir)) {
    std::error_code publishEc = {};
    std::filesystem::rename(htmlStaging, filePath, publishEc);
    if (publishEc) {
      std::error_code cleanupEc = {};
      std::filesystem::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to move the html into place: " + publishEc.message();
      }
      return false;
    }
    return true;
  }
  // Move the staged assets into place, keeping the previous folder until the new one is there.
  const bool hadResources = std::filesystem::exists(resourceDir);
  if (hadResources) {
    // The directory is shared with whatever else the caller keeps there: this export only owns the
    // files it just staged. Carrying the rest over keeps a `keep.txt` the user put beside the assets
    // from disappearing because a new export happened.
    std::error_code mergeEc = {};
    if (!PreserveResourceEntries(resourceDir, stagingDir, mergeEc)) {
      std::error_code cleanupEc = {};
      std::filesystem::remove_all(stagingDir, cleanupEc);
      std::filesystem::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to preserve existing resources: " + mergeEc.message();
      }
      return false;
    }
    std::filesystem::rename(resourceDir, backupDir, ec);
    if (ec) {
      std::error_code cleanupEc = {};
      std::filesystem::remove_all(stagingDir, cleanupEc);
      std::filesystem::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to replace the resource directory: " + ec.message();
      }
      return false;
    }
  }
  std::filesystem::rename(stagingDir, resourceDir, ec);
  if (ec) {
    std::error_code restoreEc = {};
    if (hadResources) {
      std::filesystem::rename(backupDir, resourceDir, restoreEc);
    }
    std::error_code cleanupEc = {};
    std::filesystem::remove_all(stagingDir, cleanupEc);
    std::filesystem::remove(htmlStaging, cleanupEc);
    if (errorMsg) {
      *errorMsg = "failed to move the resource directory into place: " + ec.message();
    }
    return false;
  }
  // The markup is published last: until this point the previous html and its assets were both intact,
  // so a failure here can put that pair back instead of leaving a new html next to old resources.
  {
    std::error_code publishEc = {};
    std::filesystem::rename(htmlStaging, filePath, publishEc);
    if (publishEc) {
      std::error_code restoreEc = {};
      std::filesystem::remove_all(resourceDir, restoreEc);
      if (hadResources) {
        std::filesystem::rename(backupDir, resourceDir, restoreEc);
      }
      std::error_code cleanupEc = {};
      std::filesystem::remove(htmlStaging, cleanupEc);
      if (errorMsg) {
        *errorMsg = "failed to move the html into place: " + publishEc.message();
      }
      return false;
    }
  }
  if (hadResources) {
    std::error_code backupEc = {};
    std::filesystem::remove_all(backupDir, backupEc);
  }
  return true;
}

std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& document, const Options& options,
                                           std::string* errorMsg,
                                           std::vector<std::string>* warnings) {
  return ToData(document, options, false, errorMsg, warnings);
}

std::shared_ptr<Data> HTMLExporter::ToData(PAGXDocument& document, const Options& options,
                                           bool exportAnimations, std::string* errorMsg,
                                           std::vector<std::string>* warnings) {
  if (!CheckOutputViewExportSupport(document, "HTML", errorMsg)) {
    return nullptr;
  }
#if defined(PAG_BUILD_HTML) || defined(PAG_BUILD_PPT)
  auto normalized = NormalizeHTMLExportOptions(options);
  MemZipWriter zipWriter;
  HTMLWriterContext ctx;
  ctx.docWidth = document.width;
  ctx.docHeight = document.height;
  ctx.zipWriter = &zipWriter;
  ctx.staticImgUrlPrefix = "assets/";
  ctx.rasterScale = std::clamp(normalized.rasterScale, 0.01f, 4.0f);
  ctx.warnings = warnings;

  auto html = BuildHTML(document, HTMLOutputMode::FullDocument, normalized,
                        normalized.bakeUnsupported, ctx, exportAnimations, errorMsg);
  if (html.empty()) {
    if (errorMsg && errorMsg->empty()) {
      *errorMsg = "document produced no HTML output.";
    }
    return nullptr;
  }
  if (!ctx.zipWriteError.empty()) {
    if (errorMsg) {
      *errorMsg = "failed to write resource into archive: " + ctx.zipWriteError;
    }
    return nullptr;
  }
  if (!zipWriter.write("index.html", html.data(), html.size(), errorMsg)) {
    return nullptr;
  }
  return zipWriter.finish(errorMsg);
#else
  (void)document;
  (void)options;
  (void)warnings;
  (void)exportAnimations;
  if (errorMsg) {
    *errorMsg = "HTML ZIP export requires PAG_BUILD_HTML or PAG_BUILD_PPT.";
  }
  return nullptr;
#endif
}

}  // namespace pagx
