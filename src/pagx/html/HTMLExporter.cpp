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
#include <cctype>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "pagx/PAGXExporter.h"
#include "pagx/html/HTMLAnimationWriter.h"
#include "pagx/html/HTMLBuilder.h"
#include "pagx/html/HTMLPage.h"
#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/html/HTMLStructure.h"
#include "pagx/html/HTMLStyleExtractor.h"
#include "pagx/html/HTMLTextureFilterRenderer.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CEmitter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Font.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/Woff2FontGenerator.h"

namespace pagx {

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

static std::string FinishHTMLPage(const HTMLPageContent& page, HTMLOutputMode mode) {
  if (mode == HTMLOutputMode::Fragment) {
    auto contents = page.head + (page.head.empty() ? "" : "\n") + page.body;
    return page.scopeAttribute.empty()
               ? contents
               : "<div" + page.scopeAttribute + ">\n" + contents + "</div>\n";
  }
  auto language = page.language.empty() ? "" : " lang=\"" + page.language + "\"";
  return "<!DOCTYPE html>\n<html" + language +
         ">\n<head>\n<meta charset=\"utf-8\"/>\n"
         "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"/>\n" +
         page.head + "\n</head>\n<body>\n" + page.body + "\n</body>\n</html>\n";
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

}  // namespace

static HTMLPageContent BuildRenderedPage(PAGXDocument& doc, const d2c::Frame& frame,
                                         HTMLOutputMode mode, const HTMLExportRequest& request,
                                         HTMLWriterContext& ctx, d2c::Converter* converter,
                                         HTMLD2CFrameReport& report, bool exportAnimations,
                                         std::string* errorMsg) {
  const auto options = NormalizeHTMLExportOptions(request.rendering);
  ctx.colorBindings = request.colorBindings;
  ctx.preserveColorFallbacks = request.colorBindings && request.graphics == HTMLGraphicsMode::Handoff;
  ctx.svgSymbols = request.svgIcons;
  const bool fragment = mode == HTMLOutputMode::Fragment;
  ctx.scope = request.scopeId;
  if (fragment && ctx.scope.empty() && (HTMLStructure::Enabled(request) || request.sourceMap)) {
    ctx.scope = "p" + StableId(PAGXExporter::ToXML(doc) + "#" + std::to_string(frame.index));
  }
  std::optional<HTMLStructure> structure;
  if (HTMLStructure::Enabled(request)) {
    structure.emplace(doc, frame, request, converter, ctx);
    ctx.structure = &*structure;
  }
  ctx.pageRoot = frame.layer;
  ctx.pageOrigin = {frame.bounds.x, frame.bounds.y};
  ctx.docWidth = frame.bounds.width;
  ctx.docHeight = frame.bounds.height;
  ctx.rasterScale = std::clamp(options.rasterScale, 0.01f, 4.0f);

  HTMLAnimationSession animSession(doc, ctx, exportAnimations);

  // Sample the preceding paint for each compatible PlusDarker occurrence on this page.
  // The layer writer embeds each sample in its arithmetic SVG filter.
  HTMLPlusDarkerRenderer::RenderAll(doc, &ctx);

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
    auto result = BuildWoff2FromFont(font, fontId, structure ? structure->aliases(font) : nullptr);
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
  if (options.bakeUnsupported) {
    HTMLTextureFilterRenderer::RenderAll(doc, &ctx, ctx.rasterScale, &ctx.bakedTextureLayers);
  }

  HTMLBuilder html(0, 4096);
  HTMLBuilder defs(2, 4096);
  HTMLWriter writer(&defs, &ctx, &doc);

  // Root div
  std::string rootStyle = "position:relative;width:" + CssFloatToString(ctx.docWidth) +
                          "px;height:" + CssFloatToString(ctx.docHeight) + "px;overflow:hidden";
  html.openTag("div");
  html.addAttr("data-pagx-version", "1.0");

  html.addAttr("style", rootStyle);
  html.closeTagStart();

  // Render layers into body content
  HTMLBuilder body(1, 4096);
  if (frame.layer) {
    writer.writeLayer(body, frame.layer);
  } else {
    for (size_t i = 0; i < doc.layers.size(); ++i) {
      auto* layer = doc.layers[i];
      if (structure) structure->beginChild(body, nullptr, i);
      // A layer referenced as another layer's mask is a clip shape, not content. Importers keep it
      // visible for downstream consumers, so the visibility check alone cannot skip it.
      if (!ctx.maskReferenceLayers.count(layer)) writer.writeLayer(body, layer);
      if (structure) structure->endChild(body, nullptr, i);
    }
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

  if (!animationCss.empty()) {
    html.openTag("style");
    html.closeTagStart();
    html.addRawContent(animationCss);
    html.closeTag();  // </style>
  }

  html.addRawContent(bodyStr);
  if (ctx.sources) html.addRawContent(ctx.sources->html());

  html.closeTag();  // </div>

  std::string nativeHTML = RoundCoordinatesInHTML(html.release());

  HTMLPageContent page;
  std::string sharedStyles;
  if (options.extractStyleSheet) {
    std::string selectorPrefix, classPrefix;
    if (!ctx.scope.empty()) {
      if (fragment) selectorPrefix = "[data-pagx-scope=\"" + ctx.scope + "\"] ";
      else classPrefix = "pagx-" + ctx.scope + "-";
    }
    auto extracted = HTMLStyleExtractor::ExtractStyles(nativeHTML, selectorPrefix, classPrefix);
    nativeHTML = std::move(extracted.markup);
    sharedStyles = std::move(extracted.styleBlock);
    report.cssClasses = extracted.classCount;
  }

  auto w = CssFloatToString(ctx.docWidth), h = CssFloatToString(ctx.docHeight);
  report.fit = request.fit == HTMLD2CFit::Auto
                   ? (ctx.docWidth <= 750 ? HTMLD2CFit::Rem : HTMLD2CFit::Scale)
                   : request.fit;
  if (structure) nativeHTML += structure->finish();
  if (request.googleFonts || !request.fontCSS.empty()) {
    page.head += FontLinks(
        request, structure ? structure->fontWeights : std::map<std::string, std::set<int>>{});
  }
  if (report.fit != HTMLD2CFit::None) {
    auto cap = (report.fit == HTMLD2CFit::Vw || report.fit == HTMLD2CFit::Rem)
                   ? std::max(1.f, 750.f / ctx.docWidth)
                   : 1.f;
    auto unit = fragment ? "100cqw" : "100vw";
    std::string measure =
        "min(" + CssFloatToString(cap * 100) + "px,calc(" + unit + " * 100 / " + w + "))";
    if (!fragment && report.fit == HTMLD2CFit::Rem) {
      page.head += "<style>html{font-size:" + measure + "}</style>\n";
      measure = "1rem";
    }
    page.body =
        "<div data-pagx-fit=\"\" style=\"container-type:inline-size;overflow:hidden\">"
        "<i aria-hidden=\"true\" style=\"position:absolute;visibility:hidden;width:" +
        measure + "\"></i><div style=\"width:" + w + "px;transform-origin:0 0\">" + nativeHTML +
        "</div><script>(function(){const host=document.currentScript.parentElement,"
        "probe=host.firstElementChild,page=probe.nextElementSibling;function fit(){"
        "const k=probe.getBoundingClientRect().width/100;" +
        (report.fit == HTMLD2CFit::Scale ? std::string("page.style.transform='scale('+k+')';host."
                                                       "style.height=page.offsetHeight*k+'px';")
                                         : std::string("page.style.zoom=k;")) +
        "}fit();if(window.ResizeObserver){const o=new "
        "ResizeObserver(fit);o.observe(probe);o.observe(page)}"
        "else addEventListener('resize',fit)})();</script></div>";
    if (!fragment) page.head += "<style>body{margin:0;font-family:sans-serif}</style>";
  } else if (!fragment) {
    page.head += "<style>\nhtml { margin:0;padding:0;min-width:" + w + "px;min-height:" + h +
                 "px }\nbody { margin:0;padding:0;width:" + w + "px;height:" + h +
                 "px;overflow:auto;font-family:sans-serif }\n</style>";
    page.body = "<div data-pagx-viewport=\"\" style=\"position:relative;width:" + w +
                "px;height:" + h + "px;overflow:visible\">\n" + nativeHTML + "\n</div>";
  } else
    page.body = std::move(nativeHTML);
  if (!fontFaceRules.empty()) page.head += "<style>\n" + fontFaceRules + "</style>\n";
  page.head += sharedStyles;
  if (!ctx.scope.empty()) {
    auto attr = " data-pagx-scope=\"" + ctx.scope + "\"";
    if (fragment) page.scopeAttribute = attr;
    else
      page.body = "<div" + attr + ">" + page.body + "</div>";
  }
  return page;
}

std::string BuildHTML(PAGXDocument& doc, const d2c::Frame& frame, HTMLOutputMode mode,
                      const HTMLExportRequest& request, HTMLWriterContext& ctx,
                      d2c::Converter* converter, HTMLD2CFrameReport& report, bool exportAnimations,
                      std::string* errorMsg, const d2c::D2CNode* prepared) {
  HTMLPageContent page;
  // The complete authored handoff preset has a public component-class and asset-slot contract.
  // Other combinations keep the native layer writer, including selectively requested slots.
  if (request.graphics == HTMLGraphicsMode::Handoff && request.text == HTMLTextMode::Authored &&
      request.layout == HTMLLayoutMode::Infer && request.semantics && request.controls &&
      request.sourceMap && request.colorBindings) {
    if (exportAnimations) {
      ctx.addWarning(
          "HTMLExporter: warning: CSS animations are unavailable for D2C handoff pages.");
    }
    std::optional<d2c::D2CNode> tree;
    if (!prepared) tree = converter->buildPage(frame, report);
    d2c::SourceMap sources(converter->sourceRoot(frame.layer, report), doc.layers, *converter);
    d2c::Assets assets(ctx);
    d2c::Emitter handoff(request, report, assets, sources);
    page = handoff.content(prepared ? *prepared : *tree, mode);
    if (!assets.error.empty()) ctx.resourceError = assets.error;
  } else {
    std::optional<d2c::SourceMap> sources;
    if (request.sourceMap) {
      sources.emplace(converter->sourceRoot(frame.layer, report), doc.layers, *converter);
      ctx.sources = &*sources;
    }
    page = BuildRenderedPage(doc, frame, mode, request, ctx, converter, report, exportAnimations,
                             errorMsg);
    ctx.sources = nullptr;
    if (page.body.empty()) return {};
  }
  return FinishHTMLPage(page, mode);
}

}  // namespace pagx
