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

// HTMLParserContext methods that convert specific HTML elements (`<img>`, inline `<svg>`, the
// rounded-image-wrapper fold) into PAGX `Layer` instances. Pure layer-side helpers live in
// `HTMLLayerBuilder` and are reached through `_layerBuilder` here. Text-fragment building is
// handled by `HTMLTextFragmentBuilder` and reached through `_textFragmentBuilder`.

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include "base/utils/MathUtil.h"
#include "pagx/SVGImporter.h"
#include "pagx/html/importer/HTMLDetail.h"
#include "pagx/html/importer/HTMLParserContext.h"
#include "pagx/html/importer/HTMLValueParser.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/svg/SVGCssRules.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/MaskType.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StringUtils.h"
#include "pagx/xml/XMLDOM.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/PathMeasure.h"

namespace pagx {

using namespace pagx::html;

namespace {

// External `.svg` URL — i.e. ends with `.svg` and is not an inline `data:` URI. Such
// sources route through an SVG import directive rather than a raster image fill.
bool IsExternalSvgSrc(const std::string& src) {
  if (src.size() <= 4) return false;
  if (IsDataUri(src)) return false;
  return ToLower(src.substr(src.size() - 4)) == ".svg";
}

// True for an `http(s):` reference. An import directive's `source` is read from disk by
// `pagx resolve`, so a remote `.svg` can never be expanded — its bytes only reach the document
// once the snapshot has inlined them, which turns the reference into a `data:` URI.
bool IsRemoteUrl(const std::string& src) {
  return src.compare(0, 7, "http://") == 0 || src.compare(0, 8, "https://") == 0;
}

// True when an SVG background source can actually be expanded by `pagx resolve`: an inline
// `data:` payload (`decoded` non-empty) or a file reference. A remote URL cannot, and it only
// survives to this point when the snapshot could not inline its bytes.
bool IsResolvableSvgSource(const std::string& src, const std::string& decoded) {
  if (!decoded.empty()) return true;
  return !IsRemoteUrl(src);
}

void SetDOMAttribute(const std::shared_ptr<DOMNode>& node, const std::string& name,
                     const std::string& value) {
  if (node == nullptr) return;
  for (auto& attribute : node->attributes) {
    if (attribute.name == name) {
      attribute.value = value;
      return;
    }
  }
  node->attributes.push_back({name, value});
}

bool IsInlineSvgLeafShape(const std::string& name) {
  return name == "rect" || name == "circle" || name == "ellipse" || name == "line" ||
         name == "polyline" || name == "polygon" || name == "path" || name == "use" ||
         name == "image";
}

// html-snapshot pins transform-origin on animated SVG shapes to two absolute pixel values. Record
// that resolved pivot in private intermediate attributes so SVG resolution can build a native
// PAGX Group around the vector contents. Hand-authored unresolved keyword/percentage origins keep
// the existing matrix-channel fallback.
bool ResolvePinnedSvgTransformOrigin(const std::unordered_map<std::string, std::string>& style,
                                     HTMLValueParser& parser, float* x, float* y) {
  auto it = style.find("transform-origin");
  if (it == style.end()) return false;
  auto tokens = SplitTopLevelWhitespace(Trim(it->second));
  if (tokens.size() != 2) return false;
  float parsedX = parser.parseAbsoluteLengthPx(tokens[0]);
  float parsedY = parser.parseAbsoluteLengthPx(tokens[1]);
  if (!std::isfinite(parsedX) || !std::isfinite(parsedY)) return false;
  *x = parsedX;
  *y = parsedY;
  return true;
}

// Resolves one axis of a per-axis sizing token (`background-size` / `mask-size`) into an
// on-element pixel length. A length (`120px`) is taken verbatim; a percentage resolves against the
// element's box axis; `auto` (and any unparseable token) returns NaN so the caller can tie the axis
// to the other one for aspect-ratio preservation.
float ResolveCssSizeAxis(const std::string& token, float boxAxis, HTMLValueParser& parser) {
  if (token.empty() || token == "auto") return NAN;
  float fraction = 0;
  if (ParseCssPercentage(token, fraction)) {
    return fraction * boxAxis;
  }
  return parser.parseAbsoluteLengthPx(token);
}

// Resolves the CSS sizing model shared by `background-size` and `mask-size` into the on-screen tile
// box for an element of `boxW` x `boxH` whose image has the intrinsic size `nativeW` x `nativeH`.
// `contain` / `cover` fit the intrinsic box into the element box keeping the aspect ratio; a
// per-axis length or percentage states that axis directly, and `auto` ties the axis to the other
// one through the intrinsic ratio (both `auto` means the intrinsic size, which is also what a
// single-value or unparseable declaration degrades to). An axis whose length cannot be recovered —
// an unknown intrinsic size on an `auto` axis, an unknown image payload — comes back as NaN so the
// caller can leave the corresponding scale untouched.
std::pair<float, float> ResolveCssTileSize(const std::string& sizeValue, float boxW, float boxH,
                                           float nativeW, float nativeH, HTMLValueParser& parser) {
  auto sizeTokens = SplitTopLevelWhitespace(sizeValue);
  std::string sizeW = sizeTokens.size() > 0 ? sizeTokens[0] : "";
  std::string sizeH = sizeTokens.size() > 1 ? sizeTokens[1] : "";
  bool hasIntrinsic = nativeW > 0 && nativeH > 0;
  if (sizeW == "contain" || sizeW == "cover") {
    if (!hasIntrinsic || !(boxW > 0) || !(boxH > 0)) return {NAN, NAN};
    float fitX = boxW / nativeW;
    float fitY = boxH / nativeH;
    float fit = (sizeW == "contain") ? std::min(fitX, fitY) : std::max(fitX, fitY);
    return {nativeW * fit, nativeH * fit};
  }
  float targetW = ResolveCssSizeAxis(sizeW, boxW, parser);
  float targetH = ResolveCssSizeAxis(sizeH, boxH, parser);
  if (std::isnan(targetW) && std::isnan(targetH)) {
    return {hasIntrinsic ? nativeW : NAN, hasIntrinsic ? nativeH : NAN};
  }
  if (std::isnan(targetW)) {
    targetW = hasIntrinsic ? targetH * nativeW / nativeH : NAN;
  } else if (std::isnan(targetH)) {
    targetH = hasIntrinsic ? targetW * nativeH / nativeW : NAN;
  }
  return {targetW, targetH};
}

// Maximum depth of layout-only `<div>` wrappers `foldRoundedImageWrapper` will skip
// past while searching for the inner `<img>`. Three is enough to cover the
// stacked wrappers the html-snapshot pipeline emits for replaced elements while
// keeping the search bounded.
constexpr int HTML_ROUND_IMAGE_MAX_WRAPPER_DEPTH = 3;

// Returns the single non-blank-text element child of `parent` (skipping blank text
// nodes), or nullptr when `parent` has zero or more than one element child, or any
// non-blank text content. Used by `foldRoundedImageWrapper` to walk past intermediate
// layout-only wrapper divs the html-snapshot pipeline inserts between an authored
// `<div border-radius;overflow:hidden>` and the inner `<img>`.
std::shared_ptr<DOMNode> FindSoleElementChild(const std::shared_ptr<DOMNode>& parent) {
  std::shared_ptr<DOMNode> only = nullptr;
  for (auto c = parent->getFirstChild(); c; c = c->getNextSibling()) {
    if (c->type == DOMNodeType::Element) {
      if (only) return nullptr;
      only = c;
    } else if (c->type == DOMNodeType::Text) {
      if (!IsBlankText(c->name)) return nullptr;
    }
  }
  return only;
}

// Tests whether `box` describes a `<div>` whose only role is to forward layout to its
// child — i.e. it has no painting effect on its own. Such intermediate wrappers must be
// stepped through by `foldRoundedImageWrapper` so a fold that conceptually applies the
// outer container's rounded clip to the inner `<img>` is not blocked when the
// html-snapshot pipeline (or hand-written markup) sandwiches a transparent positioning
// `<div>` between them.
bool IsLayoutOnlyWrapperBox(const HTMLBoxAttributes& box) {
  if (box.backgroundColorSet) return false;
  if (!box.backgroundImage.empty()) return false;
  if (box.borderRadiusSet) return false;
  if (box.borderSet) return false;
  if (!box.boxShadow.empty()) return false;
  if (!box.filter.empty()) return false;
  if (!box.backdropFilter.empty()) return false;
  if (box.opacitySet && box.opacity < 1.0f) return false;
  if (!box.mixBlendMode.empty()) return false;
  if (box.transform.valid) return false;
  if (box.paddingSet) return false;
  if (!box.maskImage.empty() || !box.clipPathRef.empty() || box.isolate) return false;
  if (box.marginTopPx != 0 || box.marginRightPx != 0 || box.marginBottomPx != 0 ||
      box.marginLeftPx != 0 || box.flexGrowSet)
    return false;
  if (HTMLLayerBuilder::hasLayoutHostAttributes(box)) return false;
  return true;
}

// Wrapper geometry must exactly cover `outer`'s content box, anchored at the top-left
// corner with no offset of its own. Mirrors the `<img>`-side check at the leaf of the
// fold so an intermediate `<div>` cannot quietly resize or offset the image relative to
// the rounded outline emitted from the outer container.
bool WrapperBoxCoversOuter(const HTMLBoxAttributes& wrapperBox, const HTMLBoxAttributes& outerBox) {
  if (std::isfinite(wrapperBox.rightPx) || std::isfinite(wrapperBox.bottomPx)) return false;
  if (std::isnan(wrapperBox.widthPx) || std::isnan(outerBox.widthPx) ||
      !pag::FloatNearlyEqual(wrapperBox.widthPx, outerBox.widthPx,
                             HTML_IMAGE_WRAPPER_TOLERANCE_PX)) {
    return false;
  }
  if (std::isnan(wrapperBox.heightPx) || std::isnan(outerBox.heightPx) ||
      !pag::FloatNearlyEqual(wrapperBox.heightPx, outerBox.heightPx,
                             HTML_IMAGE_WRAPPER_TOLERANCE_PX)) {
    return false;
  }
  float left = std::isnan(wrapperBox.leftPx) ? 0.0f : wrapperBox.leftPx;
  float top = std::isnan(wrapperBox.topPx) ? 0.0f : wrapperBox.topPx;
  if (!pag::FloatNearlyEqual(left, 0.0f, HTML_IMAGE_WRAPPER_TOLERANCE_PX) ||
      !pag::FloatNearlyEqual(top, 0.0f, HTML_IMAGE_WRAPPER_TOLERANCE_PX)) {
    return false;
  }
  return true;
}

// Maps a CSS `object-fit` keyword onto a PAGX `ScaleMode`. Empty input means
// "unset" and yields the CSS default `fill` -> `Stretch` so a plain `<img>` with
// explicit width/height matches the browser's stretch behaviour rather than the
// `ImagePattern` default `LetterBox` (which preserves aspect ratio and would
// shrink images whose intrinsic aspect differs from the box's).
ScaleMode ResolveImageScaleMode(const std::string& objectFit) {
  if (objectFit.empty() || objectFit == "fill") return ScaleMode::Stretch;
  if (objectFit == "contain") return ScaleMode::LetterBox;
  if (objectFit == "cover") return ScaleMode::Zoom;
  // none/scale-down are emitted through concrete object layout, never through this fast path.
  return ScaleMode::Stretch;
}

// Extracts the source string from a CSS `url(...)` token, stripping the wrapper, surrounding
// whitespace, and matching quotes. Returns empty when `value` is not a `url(...)` form.
std::string ExtractCssUrl(const std::string& value) {
  std::string trimmed = Trim(value);
  std::string lower = ToLower(trimmed);
  auto open = lower.find("url(");
  if (open == std::string::npos) return {};
  auto close = trimmed.rfind(')');
  if (close == std::string::npos || close <= open + 4) return {};
  std::string inner = Trim(trimmed.substr(open + 4, close - (open + 4)));
  if (inner.size() >= 2 && (inner.front() == '"' || inner.front() == '\'') &&
      inner.back() == inner.front()) {
    inner = inner.substr(1, inner.size() - 2);
  }
  std::string unescaped;
  unescaped.reserve(inner.size());
  for (size_t i = 0; i < inner.size(); ++i) {
    if (inner[i] == '\\' && i + 1 < inner.size() &&
        (inner[i + 1] == '\\' || inner[i + 1] == '\'' || inner[i + 1] == '"')) {
      unescaped.push_back(inner[++i]);
    } else {
      unescaped.push_back(inner[i]);
    }
  }
  return Trim(unescaped);
}

// Decodes a single hex digit to its 0-15 value, or -1 when not a hex digit.
int HexDigitValue(char h) {
  if (h >= '0' && h <= '9') return h - '0';
  if (h >= 'a' && h <= 'f') return h - 'a' + 10;
  if (h >= 'A' && h <= 'F') return h - 'A' + 10;
  return -1;
}

// Returns the offset of the first non-whitespace byte at or after `offset`.
size_t SkipSvgWhitespace(const std::string& text, size_t offset) {
  while (offset < text.size() && (text[offset] == ' ' || text[offset] == '\t' ||
                                  text[offset] == '\r' || text[offset] == '\n')) {
    offset++;
  }
  return offset;
}

// Removes a leading `<?xml ... ?>` prolog — together with any UTF-8 BOM and whitespace in front of
// it — from SVG text. Payloads without a prolog are returned untouched.
// A prolog is only legal at the very start of a document, so SVG bytes that keep one cannot be
// embedded as an inline `<svg>` import directive: the stray declaration makes the entire PAGX
// unparseable, and `pagx resolve` could never load the document to expand the directive it came
// from. Hand-exported files (Sketch / Figma / Illustrator) inlined verbatim as data URIs by
// html-snapshot are the usual source of one.
std::string StripXmlProlog(std::string svg) {
  size_t probe = svg.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
  probe = SkipSvgWhitespace(svg, probe);
  if (svg.compare(probe, 5, "<?xml") != 0) {
    return svg;
  }
  auto close = svg.find("?>", probe);
  if (close == std::string::npos) {
    return svg;
  }
  return svg.substr(SkipSvgWhitespace(svg, close + 2));
}

// Returns the media type declared by a `data:` URI, lower-cased and stripped of any parameters
// (`;base64`, `;charset=…`). Empty when `uri` is not a data URI or carries no media type at all.
std::string DeclaredDataUriMime(const std::string& uri) {
  if (!IsDataUri(uri)) return {};
  auto colon = uri.find(':');
  auto comma = uri.find(',');
  if (comma == std::string::npos || comma < colon) return {};
  std::string meta = uri.substr(colon + 1, comma - colon - 1);
  auto semicolon = meta.find(';');
  if (semicolon != std::string::npos) {
    meta = meta.substr(0, semicolon);
  }
  return ToLowerAscii(Trim(meta));
}

// Decodes a `data:image/svg+xml,...` URI payload into raw SVG text. Two encodings are accepted:
// base64 (what html-snapshot pages embed in `<img src>` for inline SVG icons) and percent-encoded
// (what the HTML exporter emits for mask SVGs, where only the `%XX` escapes it produced — `<`,
// `>`, `#`, `"`, `'` — plus any stray ones need undoing). Returns empty when `dataUri` is not an
// `image/svg+xml` data URI or the payload fails to decode. A leading XML prolog is dropped, since
// the result is embedded as a document fragment rather than parsed as a document of its own.
std::string DecodeSvgDataUri(const std::string& dataUri) {
  if (DeclaredDataUriMime(dataUri) != "image/svg+xml") return {};
  auto comma = dataUri.find(',');
  if (comma == std::string::npos) return {};
  std::string meta = dataUri.substr(0, comma);
  if (ToLowerAscii(meta).find("base64") != std::string::npos) {
    auto data = DecodeBase64DataURI(dataUri);
    if (data == nullptr || data->size() == 0) return {};
    return StripXmlProlog(std::string(reinterpret_cast<const char*>(data->bytes()), data->size()));
  }
  std::string out;
  out.reserve(dataUri.size() - comma);
  for (size_t i = comma + 1; i < dataUri.size(); ++i) {
    char c = dataUri[i];
    if (c == '%' && i + 2 < dataUri.size()) {
      int hi = HexDigitValue(dataUri[i + 1]);
      int lo = HexDigitValue(dataUri[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(c);
  }
  return StripXmlProlog(std::move(out));
}

// True when `src` should ride the SVG import-directive path instead of a raster image fill:
// an external `.svg` file, or an inline `data:image/svg+xml,...` URI (base64 or
// percent-encoded). `decoded` receives the decoded SVG text for the data-URI form; it stays
// empty for the external-file form, whose bytes are read at resolve time via `source`.
bool IsSvgImportSource(const std::string& src, std::string* decoded = nullptr) {
  if (IsExternalSvgSrc(src)) return true;
  std::string svg = DecodeSvgDataUri(src);
  if (svg.empty()) return false;
  if (decoded != nullptr) {
    *decoded = std::move(svg);
  }
  return true;
}

// Splits a CSS `<position>` value into its horizontal / vertical axis tokens. CSS resolves a
// single-value form as the horizontal axis with the vertical defaulting to `center` (not to the
// leading edge), so the two-token case must be distinguished from the one-token case. An empty
// value leaves both tokens empty for the `0 0` top-left default at the call site.
void SplitPositionTokens(const std::string& position, std::string& outX, std::string& outY) {
  auto tokens = SplitTopLevelWhitespace(position);
  outX = tokens.size() > 0 ? tokens[0] : std::string();
  if (tokens.size() > 1) {
    outY = tokens[1];
  } else if (tokens.size() == 1) {
    outY = "center";
  } else {
    outY.clear();
  }
}

// Reads a DOM element attribute by (case-insensitive) name, or empty when absent. `name` must be
// supplied lowercased. Inline SVG attribute names keep their authored casing (`clipPathUnits`), so
// the comparison lowercases the stored name before matching.
std::string GetDomAttribute(const std::shared_ptr<DOMNode>& node, const std::string& name) {
  if (node == nullptr) return {};
  for (const auto& attr : node->attributes) {
    if (ToLower(attr.name) == name) return attr.value;
  }
  return {};
}

// Resolves a CSS `<length-percentage>` clip coordinate against `axis` (the box width or height in
// px). Percentages resolve against the axis; unitless (only `0` is valid unitless in CSS, but any
// number is accepted leniently) and `px` lengths are taken verbatim. Returns NaN for anything else
// (calc(), unsupported units) so the caller can drop the clip-path with a diagnostic.
float ResolveClipCoord(const std::string& token, float axis) {
  std::string t = Trim(token);
  if (t.empty()) return NAN;
  float fraction = 0;
  if (ParseCssPercentage(t, fraction)) return fraction * axis;
  const char* c = t.c_str();
  char* end = nullptr;
  float num = std::strtof(c, &end);
  if (end == c) return NAN;
  std::string suffix = ToLower(Trim(std::string(end)));
  if (suffix.empty() || suffix == "px") return num;
  return NAN;
}

// Resolves the horizontal (`horizontal=true`) or vertical component of a clip-shape position token
// (`left/right/top/bottom/center` keyword or a `<length-percentage>`) into a pixel coordinate in
// the masked box's local space.
float ResolveClipPositionAxis(const std::string& token, float axis, bool horizontal) {
  std::string t = ToLower(Trim(token));
  if (t == "center") return axis / 2.0f;
  if (horizontal) {
    if (t == "left") return 0.0f;
    if (t == "right") return axis;
  } else {
    if (t == "top") return 0.0f;
    if (t == "bottom") return axis;
  }
  return ResolveClipCoord(token, axis);
}

// Splits `fn(args)` into a lowercased function name and the raw argument string between the
// outermost parentheses. Returns false when `value` is not a function form.
bool SplitCssFunction(const std::string& value, std::string& outName, std::string& outArgs) {
  std::string t = Trim(value);
  auto open = t.find('(');
  auto close = t.rfind(')');
  if (open == std::string::npos || close == std::string::npos || close <= open) return false;
  outName = ToLower(Trim(t.substr(0, open)));
  outArgs = Trim(t.substr(open + 1, close - open - 1));
  return true;
}

// Resolves one ellipse radius against its box axis. CSS permits the closest-side / farthest-side
// keywords independently on each axis; an omitted radius defaults to closest-side.
float ResolveEllipseRadius(const std::string& token, float axis, float center) {
  std::string value = ToLower(Trim(token));
  if (value.empty() || value == "closest-side") return std::min(center, axis - center);
  if (value == "farthest-side") return std::max(center, axis - center);
  return ResolveClipCoord(token, axis);
}

// Converts a CSS `clip-path` basic shape into SVG geometry expressed in the masked box's local
// pixel space (0..w, 0..h). The emitted shape(s) are painted opaque white by the framing <svg> and
// parsed through SVGImporter into a contour mask, exactly like a resolved `url(#id)` <clipPath>.
// Supports `polygon()`, `path()`, `circle()`, `ellipse()` and `inset()`; returns empty when the
// shape is malformed or uses an out-of-subset feature so the caller can drop it with a diagnostic.
std::string BuildClipShapeGeometry(const std::string& value, float w, float h) {
  std::string name;
  std::string args;
  if (!SplitCssFunction(value, name, args)) return {};

  if (name == "polygon") {
    auto items = SplitTopLevelCommas(args);
    if (items.empty()) return {};
    // An optional leading `<fill-rule>` (`nonzero` | `evenodd`) is its own comma-separated token.
    std::string fillRule;
    size_t start = 0;
    std::string firstLc = ToLower(Trim(items[0]));
    if (firstLc == "evenodd" || firstLc == "nonzero") {
      if (firstLc == "evenodd") fillRule = "evenodd";
      start = 1;
    }
    std::string points;
    for (size_t i = start; i < items.size(); ++i) {
      auto xy = SplitTopLevelWhitespace(items[i]);
      if (xy.size() < 2) return {};
      float x = ResolveClipCoord(xy[0], w);
      float y = ResolveClipCoord(xy[1], h);
      if (std::isnan(x) || std::isnan(y)) return {};
      if (!points.empty()) points += ' ';
      points += CssFloatToString(x) + "," + CssFloatToString(y);
    }
    if (points.empty()) return {};
    std::string el = "<polygon points=\"" + points + "\"";
    if (!fillRule.empty()) el += " fill-rule=\"" + fillRule + "\"";
    el += "/>";
    return el;
  }

  if (name == "path") {
    // path( [<fill-rule>,]? <string> ). A `<fill-rule>` prefix is only present when the value does
    // not start with the quoted path string (whose `d` data itself contains commas).
    std::string rest = Trim(args);
    if (!rest.empty() && rest.front() != '"' && rest.front() != '\'') {
      auto comma = rest.find(',');
      if (comma != std::string::npos) rest = Trim(rest.substr(comma + 1));
    }
    if (rest.size() >= 2 && (rest.front() == '"' || rest.front() == '\'') &&
        rest.back() == rest.front()) {
      rest = rest.substr(1, rest.size() - 2);
    }
    if (rest.empty()) return {};
    return "<path d=\"" + rest + "\"/>";
  }

  if (name == "circle") {
    // circle( [<radius>]? [at <position>]? )
    auto tokens = SplitTopLevelWhitespace(args);
    std::string radiusTok;
    std::vector<std::string> posTokens;
    size_t i = 0;
    if (i < tokens.size() && ToLower(tokens[i]) != "at") {
      radiusTok = tokens[i];
      ++i;
    }
    if (i < tokens.size() && ToLower(tokens[i]) == "at") {
      for (++i; i < tokens.size(); ++i) posTokens.push_back(tokens[i]);
    }
    float cx = posTokens.size() >= 1 ? ResolveClipPositionAxis(posTokens[0], w, true) : w / 2.0f;
    float cy = posTokens.size() >= 2 ? ResolveClipPositionAxis(posTokens[1], h, false) : h / 2.0f;
    if (std::isnan(cx) || std::isnan(cy)) return {};
    float r = NAN;
    std::string rl = ToLower(Trim(radiusTok));
    if (rl.empty() || rl == "closest-side") {
      r = std::min(std::min(cx, w - cx), std::min(cy, h - cy));
    } else if (rl == "farthest-side") {
      r = std::max(std::max(cx, w - cx), std::max(cy, h - cy));
    } else {
      float fraction = 0;
      // A percentage radius resolves against `sqrt(w^2 + h^2) / sqrt(2)` per the CSS shapes spec.
      if (ParseCssPercentage(radiusTok, fraction)) {
        r = fraction * std::sqrt(w * w + h * h) / std::sqrt(2.0f);
      } else {
        r = ResolveClipCoord(radiusTok, w);
      }
    }
    if (std::isnan(r) || r <= 0) return {};
    return "<circle cx=\"" + CssFloatToString(cx) + "\" cy=\"" + CssFloatToString(cy) + "\" r=\"" +
           CssFloatToString(r) + "\"/>";
  }

  if (name == "ellipse") {
    // ellipse( [<rx> <ry>]? [at <position>]? )
    auto tokens = SplitTopLevelWhitespace(args);
    std::vector<std::string> radii;
    std::vector<std::string> posTokens;
    size_t i = 0;
    for (; i < tokens.size() && ToLower(tokens[i]) != "at"; ++i) radii.push_back(tokens[i]);
    if (i < tokens.size() && ToLower(tokens[i]) == "at") {
      for (++i; i < tokens.size(); ++i) posTokens.push_back(tokens[i]);
    }
    float cx = posTokens.size() >= 1 ? ResolveClipPositionAxis(posTokens[0], w, true) : w / 2.0f;
    float cy = posTokens.size() >= 2 ? ResolveClipPositionAxis(posTokens[1], h, false) : h / 2.0f;
    if (std::isnan(cx) || std::isnan(cy)) return {};
    float rx = ResolveEllipseRadius(radii.size() > 0 ? radii[0] : "", w, cx);
    float ry = ResolveEllipseRadius(radii.size() > 1 ? radii[1] : "", h, cy);
    if (std::isnan(rx) || std::isnan(ry) || rx <= 0 || ry <= 0) return {};
    return "<ellipse cx=\"" + CssFloatToString(cx) + "\" cy=\"" + CssFloatToString(cy) +
           "\" rx=\"" + CssFloatToString(rx) + "\" ry=\"" + CssFloatToString(ry) + "\"/>";
  }

  if (name == "inset") {
    // inset( <top> <right>? <bottom>? <left>? [round <border-radius>]? )
    auto tokens = SplitTopLevelWhitespace(args);
    std::vector<std::string> offs;
    std::vector<std::string> roundToks;
    bool afterRound = false;
    for (auto& tk : tokens) {
      if (!afterRound && ToLower(tk) == "round") {
        afterRound = true;
        continue;
      }
      (afterRound ? roundToks : offs).push_back(tk);
    }
    if (offs.empty() || offs.size() > 4) return {};
    // CSS edge shorthand: 1 -> all, 2 -> (top/bottom, left/right), 3 -> (top, left/right, bottom),
    // 4 -> (top, right, bottom, left).
    std::string tS = offs[0];
    std::string rS = offs.size() >= 2 ? offs[1] : offs[0];
    std::string bS = offs.size() >= 3 ? offs[2] : tS;
    std::string lS = offs.size() >= 4 ? offs[3] : rS;
    float top = ResolveClipCoord(tS, h);
    float right = ResolveClipCoord(rS, w);
    float bottom = ResolveClipCoord(bS, h);
    float left = ResolveClipCoord(lS, w);
    if (std::isnan(top) || std::isnan(right) || std::isnan(bottom) || std::isnan(left)) return {};
    float rw = w - left - right;
    float rh = h - top - bottom;
    if (rw <= 0 || rh <= 0) return {};
    std::string rect = "<rect x=\"" + CssFloatToString(left) + "\" y=\"" + CssFloatToString(top) +
                       "\" width=\"" + CssFloatToString(rw) + "\" height=\"" +
                       CssFloatToString(rh) + "\"";
    // Only the uniform `round <r>` form is modelled; the elliptical / per-corner border-radius
    // grammar collapses to the first radius token applied to both axes.
    if (!roundToks.empty()) {
      float rr = ResolveClipCoord(roundToks[0], w);
      if (!std::isnan(rr) && rr > 0) rect += " rx=\"" + CssFloatToString(rr) + "\"";
    }
    rect += "/>";
    return rect;
  }

  return {};
}

}  // namespace

bool HTMLParserContext::foldRoundedImageWrapper(const std::shared_ptr<DOMNode>& element,
                                                const HTMLBoxAttributes& box, Layer* layer) {
  if (!box.borderRadiusSet || !box.clipOverflow) return false;
  if (box.borderSet || box.paddingSet) return false;
  if (HTMLLayerBuilder::hasLayoutHostAttributes(box)) return false;
  if (HTMLLayerBuilder::usesBackgroundLayout(box) || HTMLLayerBuilder::needsLayoutSize(layer, box))
    return false;

  // Walk down through up to `HTML_ROUND_IMAGE_MAX_WRAPPER_DEPTH` intermediate
  // layout-only `<div>` wrappers that share `element`'s content box. The
  // html-snapshot pipeline emits one such wrapper per `<img>` (see
  // `renderBoxedReplaced` in `tools/html-snapshot/lib/browser-snapshot.ts`)
  // for border-overlay routing, and authored HTML occasionally adds another for
  // positioning / aspect-ratio. Without this loop the fold would only match the
  // wrapper-direct-on-img layout and render those nested cases as a square box
  // through the outer container's transparent rounded layer.
  std::shared_ptr<DOMNode> img = FindSoleElementChild(element);
  for (int depth = 0; depth < HTML_ROUND_IMAGE_MAX_WRAPPER_DEPTH; ++depth) {
    if (!img) return false;
    if (img->name == "img") break;
    if (img->name != "div") return false;
    HTMLBoxAttributes wrapperBox = _styleCascade->computeBoxAttributes(img);
    if (!IsLayoutOnlyWrapperBox(wrapperBox)) return false;
    if (!_styleCascade->getStyleProperty(img, "animation").empty()) return false;
    if (!WrapperBoxCoversOuter(wrapperBox, box)) return false;
    img = FindSoleElementChild(img);
  }
  if (!img || img->name != "img") return false;

  // Reject SVG sources up front: they ride an import directive, not a raster fill.
  auto* srcAttr = img->findAttribute("src");
  if (!srcAttr || srcAttr->empty()) return false;
  const std::string& src = *srcAttr;
  if (IsSvgImportSource(src)) return false;

  // The image must exactly cover the outer wrapper's content box, anchored at
  // top-left — otherwise the rounded clip would shape only part of the visible
  // image and folding would stretch it across the wrapper.
  HTMLBoxAttributes imgBox = _styleCascade->computeBoxAttributes(img);
  if (!WrapperBoxCoversOuter(imgBox, box)) return false;
  if (!_styleCascade->getStyleProperty(img, "animation").empty()) return false;
  if (!imgBox.objectPosition.isCenter() || imgBox.objectFit == "none" ||
      imgBox.objectFit == "scale-down" || !IsLayoutOnlyWrapperBox(imgBox) || imgBox.paddingSet ||
      imgBox.clipOverflow)
    return false;

  auto* imageNode = registerImageResource(resolveImageSource(src));
  if (!imageNode) return false;

  // The rounded Rectangle emitted by applyBackgroundVisuals() above is now the actual
  // fill geometry, so the rectangular clip the importer would have written from
  // `overflow: hidden` is redundant.
  layer->clipToBounds = false;

  auto fill = _document->makeNode<Fill>();
  auto pattern = _document->makeNode<ImagePattern>();
  pattern->image = imageNode;
  pattern->scaleMode = ResolveImageScaleMode(imgBox.objectFit);
  fill->color = pattern;
  layer->contents.push_back(fill);

  // The fold collapses the wrapper + inner `<img>` into a single layer. The wrapper's own
  // `data-*` were already forwarded when its layer attributes were applied; forward the inner
  // `<img>`'s too so image-carried custom data (e.g. `data-id`) is not lost to the fold.
  _layerBuilder->forwardDataAttributes(layer, img);

  // Use assignElementId (not a bare _idAllocator->assign) so an `animation` style on the folded
  // element is still recorded for later PAGX animation emission.
  assignElementId(layer, element);
  return true;
}

Layer* HTMLParserContext::convertImage(const std::shared_ptr<DOMNode>& element,
                                       const HTMLBoxAttributes& box) {
  const auto* srcAttr = element->findAttribute("src");
  const std::string src = srcAttr ? *srcAttr : std::string();
  std::string svgContent;
  std::string svgSource;
  bool svg = resolveSvgSource(src, svgSource, svgContent);
  Image* image =
      svg || src.empty() || IsExternalSvgSrc(src) || DeclaredDataUriMime(src) == "image/svg+xml"
          ? nullptr
          : registerImageResource(resolveImageSource(src));
  if (!svg && !image) {
    warn("html: <img> missing src; image preserved with unresolved source");
    image = _imageResources->createPlaceholder();
  }
  auto intrinsic = imageIntrinsicSize(element, image, svgSource, svgContent);
  auto* layer = _document->makeNode<Layer>();
  _layerBuilder->applySizeAndPosition(layer, box);
  _layerBuilder->applyLayerAttributes(layer, element, box);

  // Retain the compact representation only where the renderer's centered fit is equivalent.
  bool compact = !svg && box.objectPosition.isCenter() && box.objectFit != "none" &&
                 box.objectFit != "scale-down" && !box.paddingSet && !box.borderSet &&
                 box.maskImage.empty() && box.clipPathRef.empty() &&
                 !HTMLLayerBuilder::needsLayoutSize(layer, box);
  if (compact) {
    auto* fill = _document->makeNode<Fill>();
    auto* pattern = _document->makeNode<ImagePattern>();
    pattern->image = image;
    pattern->scaleMode = ResolveImageScaleMode(box.objectFit);
    fill->color = pattern;
    _layerBuilder->applyBackgroundVisuals(layer, box, fill);
    _layerBuilder->applyBoxTransform(layer, box, element->name);
    auto* wrapper = _layerBuilder->maybeSplitBoxShadowFromClip(layer);
    assignElementId(wrapper, element);
    return wrapper;
  }
  if (image && !std::isfinite(intrinsic.width) && !std::isfinite(intrinsic.height) &&
      !box.objectFit.empty() && box.objectFit != "fill") {
    warn("html: image natural size unavailable; preserving the image slot with default sizing");
  }

  // Supply intrinsic preferred sizes for auto axes. Percentages, opposite-edge constraints,
  // and flex still take precedence in the normal layout pass.
  float insetX = box.padding.left + box.padding.right + 2 * box.borderWidthPx;
  float insetY = box.padding.top + box.padding.bottom + 2 * box.borderWidthPx;
  float preferredW = intrinsic.width, preferredH = intrinsic.height;
  if (intrinsic.ratio > 0) {
    if (std::isfinite(box.widthPx) && !std::isfinite(box.heightPx))
      preferredH = std::max(0.f, box.widthPx - insetX) / intrinsic.ratio;
    else if (std::isfinite(box.heightPx) && !std::isfinite(box.widthPx))
      preferredW = std::max(0.f, box.heightPx - insetY) * intrinsic.ratio;
  }
  if (!std::isfinite(preferredW) || !std::isfinite(preferredH)) {
    ResolveHTMLObjectSize(intrinsic, "none", 300, 150, preferredW, preferredH);
  }
  if (std::isnan(layer->width)) layer->width = preferredW + insetX;
  if (std::isnan(layer->height)) layer->height = preferredH + insetY;
  // Image contents always clip to their content box. Decorations and shadows have their own
  // paint layer, so overflow must not clip the whole element including its outer shadow.
  layer->clipToBounds = false;
  _pendingImageLayouts.push_back({layer, element, box, intrinsic, image, svgSource, svgContent});
  assignElementId(layer, element);
  return layer;
}

Layer* HTMLParserContext::convertInlineSvg(const std::shared_ptr<DOMNode>& element,
                                           const HTMLBoxAttributes& box,
                                           const HTMLInheritedStyle& inherited) {
  auto* layer = _document->makeNode<Layer>();
  _layerBuilder->applySizeAndPosition(layer, box);
  _layerBuilder->applyLayerAttributes(layer, element, box);
  _layerBuilder->applyBoxTransform(layer, box, element->name);

  // CSS `color` cascades into the SVG and is what `currentColor` resolves to.
  // `resolveInheritedStyle` returns the style descendants see, but `resolvedTextColor`
  // is the *element's own* colour after applying any `style="color: …"` on the
  // SVG itself — exactly what `currentColor` should resolve to at the SVG root.
  HTMLInheritedStyle svgStyle = _styleCascade->resolveInheritedStyle(element, inherited);
  std::string rootColor = HTMLInlineSvgEmitter::formatColorForAttribute(svgStyle.resolvedTextColor);
  _svgEmitter->resolveCurrentColor(element, rootColor);

  // The standalone SVG must retain the resolved family from the HTML cascade.
  _svgEmitter->applyRootFontFamily(element, svgStyle.primaryFontFamily);

  // Rewrite the exporter's conic-gradient-stroke workaround (`<mask>` + `<foreignObject>` with a
  // CSS-gradient `<div>`) back into native stroked shapes. The downstream SVG importer does not
  // understand `<foreignObject>` and would otherwise paint the masked region opaque black, dropping
  // the shape. Run before defs injection so the cleaned tree drives the remaining passes.
  _svgEmitter->reconstructForeignObjectPaints(element, *_valueParser);

  // Pull in any shared `<defs>` (gradients/patterns/clip paths) this SVG references by id but
  // does not itself define, so the standalone import directive resolves `url(#…)` locally.
  _svgEmitter->injectReferencedDefs(element);

  // `applyLayerAttributes` already hoisted the SVG element's CSS `opacity` onto `layer->alpha`.
  // Strip the root `<svg>`'s own opacity before serialising so the nested SVG importer does not
  // apply it a second time (which would multiply the two and wash the shape out).
  if (box.opacitySet) {
    _svgEmitter->stripRootOpacity(element);
  }

  // Record animated shape descendants before serialisation so any minted `id` is baked into the
  // import directive and the SVG importer can derive matching Fill / Stroke painter ids. The class
  // rules come from the same SVG document scope the SVG importer will parse, so an animated shape's
  // baseline transform matches its resolved static matrix.
  std::unordered_map<std::string, std::string> classRules;
  CollectSvgClassRules(element, &classRules);
  collectInlineSvgShapeAnimations(element, classRules);

  Layer* importHost = layer;
  if (HTMLLayerBuilder::hasBackgroundVisuals(box)) {
    HTMLBoxAttributes underlayBox = box;
    underlayBox.borderSet = false;
    _layerBuilder->applyBackgroundVisuals(layer, underlayBox);

    importHost = _document->makeNode<Layer>();
    // Resolve the SVG in the same viewport as its HTML host. Percent-only children are not
    // measured until after imports resolve, which otherwise uses the unscaled viewBox size.
    if (!std::isnan(layer->width)) importHost->width = layer->width;
    else
      importHost->percentWidth = 100.0f;
    if (!std::isnan(layer->height)) importHost->height = layer->height;
    else
      importHost->percentHeight = 100.0f;
    layer->children.push_back(importHost);

    if (box.borderSet) {
      HTMLBoxAttributes borderBox = box;
      borderBox.backgroundColorSet = false;
      borderBox.backgroundImage.clear();
      borderBox.boxShadow.clear();
      borderBox.backdropFilter.clear();
      auto* borderOverlay = _document->makeNode<Layer>();
      borderOverlay->percentWidth = 100.0f;
      borderOverlay->percentHeight = 100.0f;
      borderOverlay->includeInLayout = false;
      _layerBuilder->applyBackgroundVisuals(borderOverlay, borderBox);
      layer->children.push_back(borderOverlay);
    }
  }
  importHost->importDirective.content = restrictSvg(_svgEmitter->serialize(element));
  importHost->importDirective.format = "svg";
  importHost->importDirective.useSVGViewport = true;
  auto* wrapper = _layerBuilder->maybeSplitBoxShadowFromClip(layer);
  assignElementId(wrapper, element);
  return wrapper;
}

void HTMLParserContext::collectInlineSvgShapeAnimations(
    const std::shared_ptr<DOMNode>& node,
    const std::unordered_map<std::string, std::string>& classRules) {
  if (node == nullptr) {
    return;
  }
  for (auto child = node->getFirstChild(); child; child = child->getNextSibling()) {
    if (child->type != DOMNodeType::Element) {
      continue;
    }
    const std::string* styleAttr = child->findAttribute("style");
    if (styleAttr != nullptr) {
      std::unordered_map<std::string, std::string> inlineStyle;
      ParseStyleString(*styleAttr, inlineStyle);
      // Only inline animation declarations are collected; class rules declaring animations are
      // intentionally not a trigger.
      if (inlineStyle.count("animation") > 0 || inlineStyle.count("animation-name") > 0) {
        // Baselines resolve exactly like the SVG importer: inline style > class rules > the
        // presentation attribute.
        std::unordered_map<std::string, std::string> style;
        ParseStyleString(CollectSvgClassDeclarations(classRules, child), style);
        for (const auto& property : inlineStyle) {
          style[property.first] = property.second;
        }
        if (style.find("transform") == style.end()) {
          const std::string* transformAttr = child->findAttribute("transform");
          if (transformAttr != nullptr) {
            style["transform"] = *transformAttr;
          }
        }
        // A stable id must survive serialisation so the SVG importer can key the derived painter
        // ids off it. Reuse an authored id; otherwise mint a fresh non-colliding one.
        std::string id;
        const std::string* idAttr = child->findAttribute("id");
        if (idAttr != nullptr && !idAttr->empty()) {
          id = *idAttr;
        } else {
          id = _idAllocator->generateUnique("svgshape");
          bool replaced = false;
          for (auto& attr : child->attributes) {
            if (attr.name == "id") {
              attr.value = id;
              replaced = true;
              break;
            }
          }
          if (!replaced) {
            child->attributes.push_back(DOMAttribute{std::string("id"), id});
          }
        }

        // `stroke-dashoffset` keyframes are captured in author space (normalised by `pathLength`);
        // resolve the real-to-author length ratio here where the geometry `d` is available, matching
        // the static dash scaling the SVG importer applies (SVGParserContext::computePathTotalLength).
        float dashScale = 1.0f;
        const std::string* pathLen = child->findAttribute("pathLength");
        const std::string* dAttr = child->findAttribute("d");
        if (pathLen != nullptr && dAttr != nullptr && child->name == "path") {
          float authorLength = std::strtof(pathLen->c_str(), nullptr);
          if (authorLength > 0.0f) {
            tgfx::Path path = ToTGFX(PathDataFromSVGString(*dAttr));
            if (!path.isEmpty()) {
              auto measure = tgfx::PathMeasure::MakeFrom(path);
              if (measure != nullptr) {
                float total = 0.0f;
                do {
                  total += measure->getLength();
                } while (measure->nextContour());
                if (total > 0.0f) {
                  dashScale = total / authorLength;
                }
              }
            }
          }
        }

        PendingSvgShapeAnimation pending;
        pending.style = std::move(style);
        pending.shapeTargetId = id;
        float rotationOriginX = 0.0f;
        float rotationOriginY = 0.0f;
        if (IsInlineSvgLeafShape(child->name) &&
            ResolvePinnedSvgTransformOrigin(pending.style, *_valueParser, &rotationOriginX,
                                            &rotationOriginY)) {
          pending.rotationTargetId = _idAllocator->generateUnique("svgrotation");
          // These attributes exist only inside the unresolved inline-SVG directive. SVGImporter
          // consumes them while resolving the directive and does not expose them as custom data.
          SetDOMAttribute(child, "pagx-rotation-group", pending.rotationTargetId);
          SetDOMAttribute(child, "pagx-rotation-origin-x", CssFloatToString(rotationOriginX));
          SetDOMAttribute(child, "pagx-rotation-origin-y", CssFloatToString(rotationOriginY));
        }
        pending.fillTargetId = id + "__fill";
        pending.strokeTargetId = id + "__stroke";
        pending.dashScale = dashScale;
        _pendingSvgShapeAnimations.push_back(std::move(pending));
      }
    }
    collectInlineSvgShapeAnimations(child, classRules);
  }
}

std::string HTMLParserContext::serializeSvg(const std::shared_ptr<DOMNode>& svgNode) {
  return _svgEmitter->serialize(svgNode);
}

void HTMLParserContext::applyMaskOrClip(Layer* layer, const HTMLBoxAttributes& box) {
  if (layer == nullptr) return;
  bool hasMaskImage = !box.maskImage.empty() && ToLower(box.maskImage).find("none") != 0;
  bool hasClipPath = !box.clipPathRef.empty();
  if (!hasMaskImage && !hasClipPath) return;
  // A mask and a clip-path on the same element is not something the exporter emits and tgfx
  // models only a single mask per layer; honour the mask-image (alpha/luminance) and warn that
  // the clip-path is dropped, matching the "one mask wins" rule.
  if (hasMaskImage && hasClipPath) {
    warn("html: element carries both mask-image and clip-path; clip-path ignored");
    hasClipPath = false;
  }

  std::string svgContent;
  MaskType maskType = MaskType::Alpha;
  if (hasMaskImage) {
    // Chromium's computed value for a gradient mask is the gradient function itself — the
    // `url(data:image/svg+xml,...)` wrapper only appears on a PAGX→HTML round-trip — so it has no
    // `url()` for the branches below to unpack and is rebuilt straight into a gradient fill.
    if (applyGradientImageMask(layer, box)) {
      return;
    }
    std::string url = ExtractCssUrl(box.maskImage);
    svgContent = DecodeSvgDataUri(url);
    if (svgContent.empty()) {
      // Not an SVG data URI. A raster `mask-image` (PNG / JPEG / WebP via a file path, `http(s)`
      // URL, or `data:image/<raster>` URI) is masked through an image-backed layer instead of the
      // SVG geometry path below. Fall back to warning and dropping only when that also fails.
      if (applyRasterImageMask(layer, box, url)) {
        return;
      }
      warn(
          "html: mask-image is not a decodable data:image/svg+xml URI or loadable raster image; "
          "ignored");
      return;
    }
    maskType = (box.maskMode == "luminance") ? MaskType::Luminance : MaskType::Alpha;
  } else {
    // CSS `clip-path`: either a `url(#id)` reference to a hidden <clipPath> def, or a basic shape
    // (`polygon()/path()/circle()/ellipse()/inset()`). Both are rebuilt into a contour mask framed
    // to the masked box's local coordinate space; the clip shapes are painted opaque white because
    // contour masking only reads their coverage, not their colour.
    float w = std::isnan(box.widthPx) ? _canvasWidth : box.widthPx;
    float h = std::isnan(box.heightPx) ? _canvasHeight : box.heightPx;
    std::string trimmedClip = Trim(box.clipPathRef);
    bool isUrl = ToLower(trimmedClip).compare(0, 4, "url(") == 0;
    std::string inner;
    // The framing viewBox maps geometry coordinates onto the pixel box. Basic shapes and
    // `userSpaceOnUse` clipPaths carry pixel coordinates (0..w / 0..h); `objectBoundingBox`
    // clipPaths carry 0..1 fractions, mapped by a unit-square viewBox at the box's pixel size.
    std::string viewBox = "0 0 " + CssFloatToString(w) + " " + CssFloatToString(h);
    if (isUrl) {
      std::string id = ExtractCssUrl(box.clipPathRef);
      if (!id.empty() && id.front() == '#') {
        id = id.substr(1);
      }
      auto clipNode = id.empty() ? nullptr : _svgEmitter->lookupSharedDef(id);
      if (clipNode == nullptr) {
        warn("html: clip-path references an unknown <clipPath> id; ignored");
        return;
      }
      for (auto child = clipNode->getFirstChild(); child; child = child->getNextSibling()) {
        inner += _svgEmitter->serialize(child);
      }
      if (inner.empty()) {
        warn("html: clip-path <clipPath> has no geometry; ignored");
        return;
      }
      std::string units = ToLower(Trim(GetDomAttribute(clipNode, "clippathunits")));
      if (units == "objectboundingbox") {
        viewBox = "0 0 1 1";
      }
    } else {
      inner = BuildClipShapeGeometry(trimmedClip, w, h);
      if (inner.empty()) {
        warn("html: unsupported clip-path basic shape; ignored");
        return;
      }
    }
    svgContent = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + CssFloatToString(w) +
                 "\" height=\"" + CssFloatToString(h) + "\" viewBox=\"" + viewBox +
                 "\" fill=\"white\">" + inner + "</svg>";
    maskType = MaskType::Contour;
  }

  auto svgDoc = SVGImporter::ParseString(restrictSvg(svgContent));
  if (svgDoc == nullptr || svgDoc->layers.empty()) {
    warn("html: failed to rebuild mask geometry from SVG; ignored");
    return;
  }
  // The SVG was imported at its intrinsic pixel size (viewBox mapped into the SVG's own
  // width/height). CSS `mask-size` / `mask-position` then scale and offset that intrinsic box onto
  // the masked element, so capture the intrinsic dimensions before the document is drained below.
  float intrinsicW = svgDoc->width;
  float intrinsicH = svgDoc->height;

  // The mask SVG produces one or more content layers (a single drawn shape in the common case).
  // Wrap them under one layout-excluded mask layer so a multi-shape clip-path also works, then
  // transplant every node from the temporary SVG document into ours.
  Layer* maskLayer = nullptr;
  if (svgDoc->layers.size() == 1) {
    maskLayer = svgDoc->layers[0];
  } else {
    maskLayer = _document->makeNode<Layer>();
    for (auto* l : svgDoc->layers) {
      maskLayer->children.push_back(l);
    }
  }
  maskLayer->includeInLayout = false;
  // CSS `mask-size` / `mask-position` scale and offset the intrinsic mask box onto the masked
  // element; replay that transform onto the mask layer. Contour clip-paths are framed to the box
  // directly above and carry no size/position, so this only applies to mask-image masks.
  if (hasMaskImage) {
    applyMaskSizeAndPosition(maskLayer, box, intrinsicW, intrinsicH);
  }
  // The mask layer needs a stable id so the exporter can serialise the `mask="@id"` reference;
  // without one the masked layer would lose its mask on a PAGX round-trip (export then re-import).
  if (maskLayer->id.empty()) {
    maskLayer->id = _idAllocator->generateUnique("mask");
  }
  // Adopt the mask's nodes. adoptNodes() renames the SVG importer's auto-generated ids (path1,
  // color1, ...) first: they are numbered from scratch per document and would otherwise collide
  // with ids this document already uses, which would report duplicates or hijack its "@id"
  // references during registration.
  // adoptNodes() drains svgDoc, so its layer list goes with the nodes.
  _document->adoptNodes(*svgDoc);

  layer->mask = maskLayer;
  layer->maskType = maskType;
  // The mask layer must be reachable in the display list for the renderer's mask lookup, and must
  // share the masked layer's local coordinate origin. Adding it as a layout-excluded child
  // satisfies both: it is walked by LayerBuilder but neither drawn (maskOwner is set on the tgfx
  // side) nor laid out (includeInLayout is false).
  if (!layer->padding.isZero()) maskLayer->referencePadding = Padding{};
  layer->children.push_back(maskLayer);
}

bool HTMLParserContext::applyRasterImageMask(Layer* layer, const HTMLBoxAttributes& box,
                                             const std::string& url) {
  if (url.empty()) return false;
  auto* imageNode = registerImageResource(resolveImageSource(url));
  if (imageNode == nullptr) return false;
  // The mask is scaled / positioned relative to its intrinsic pixel box (the CSS `mask-size` /
  // `mask-position` model), so the native dimensions must be decodable up front. A zero size means
  // the bytes could not be read — let the caller warn and drop rather than emit a degenerate mask.
  auto nativeSize = decodeImageNativeSize(imageNode);
  if (nativeSize.first <= 0 || nativeSize.second <= 0) return false;
  float intrinsicW = static_cast<float>(nativeSize.first);
  float intrinsicH = static_cast<float>(nativeSize.second);

  // Build the mask layer as a native-sized rectangle filled with the image, anchored at the origin
  // — the same coordinate convention the SVG-mask path relies on. `ScaleMode::Stretch` paints the
  // image across the full rectangle box; since the rectangle is the image's native size the paint
  // is 1:1, and `applyMaskSizeAndPosition` below then scales / offsets the whole layer to match CSS.
  auto* maskLayer = _document->makeNode<Layer>();
  auto* rect = _document->makeNode<Rectangle>();
  rect->size = {intrinsicW, intrinsicH};
  maskLayer->contents.push_back(rect);
  auto* fill = _document->makeNode<Fill>();
  auto* pattern = _document->makeNode<ImagePattern>();
  pattern->image = imageNode;
  pattern->scaleMode = ScaleMode::Stretch;
  fill->color = pattern;
  maskLayer->contents.push_back(fill);

  maskLayer->visible = false;
  maskLayer->includeInLayout = false;
  applyMaskSizeAndPosition(maskLayer, box, intrinsicW, intrinsicH);
  // A stable id keeps the `mask="@id"` reference intact across a PAGX export / re-import round-trip.
  if (maskLayer->id.empty()) {
    maskLayer->id = _idAllocator->generateUnique("mask");
  }

  layer->mask = maskLayer;
  // A raster `mask-image` defaults to `mask-mode: match-source`, which for an image source reads its
  // alpha channel; `mask-mode: luminance` opts into the luma-keyed form instead.
  layer->maskType = (box.maskMode == "luminance") ? MaskType::Luminance : MaskType::Alpha;
  if (!layer->padding.isZero()) maskLayer->referencePadding = Padding{};
  layer->children.push_back(maskLayer);
  return true;
}

bool HTMLParserContext::applyGradientImageMask(Layer* layer, const HTMLBoxAttributes& box) {
  auto value = ToLower(Trim(box.maskImage));
  if (value.rfind("linear-gradient(", 0) != 0 && value.rfind("radial-gradient(", 0) != 0 &&
      value.rfind("conic-gradient(", 0) != 0 && value.rfind("repeating-linear-gradient(", 0) != 0 &&
      value.rfind("repeating-radial-gradient(", 0) != 0 &&
      value.rfind("repeating-conic-gradient(", 0) != 0)
    return false;
  float boxW = std::isnan(box.widthPx) ? _canvasWidth : box.widthPx;
  float boxH = std::isnan(box.heightPx) ? _canvasHeight : box.heightPx;
  if (!(boxW > 0) || !(boxH > 0)) return false;
  // A generated mask has no intrinsic aspect ratio. Reuse the background layout so auto axes,
  // percentage positions and repetition use the same concrete tile geometry as CSS gradients.
  HTMLBoxAttributes paint;
  paint.widthPx = boxW;
  paint.heightPx = boxH;
  paint.backgroundImage = box.maskImage;
  paint.backgroundSize = box.maskSize;
  paint.backgroundPosition = box.maskPosition;
  paint.backgroundRepeat = box.maskRepeat;
  paint.backgroundOrigin = "border-box";
  auto* maskLayer = _document->makeNode<Layer>();
  maskLayer->width = boxW;
  maskLayer->height = boxH;
  maskLayer->includeInLayout = false;
  maskLayer->id = _idAllocator->generateUnique("mask");
  if (!_layerBuilder->applyBackgroundVisuals(maskLayer, paint)) return false;

  layer->mask = maskLayer;
  // `mask-mode: match-source` resolves to the alpha channel for a gradient, which is also the
  // form the HTML exporter rebuilds from an alpha mask layer.
  layer->maskType = (box.maskMode == "luminance") ? MaskType::Luminance : MaskType::Alpha;
  if (!layer->padding.isZero()) maskLayer->referencePadding = Padding{};
  layer->children.push_back(maskLayer);
  return true;
}

void HTMLParserContext::applyRoundedOverflowClip(Layer* layer, const HTMLBoxAttributes& box) {
  if (layer == nullptr) return;
  // Only a container that both rounds its corners and clips overflow needs a shaped clip; a plain
  // `overflow: hidden` (no radius) keeps the cheaper rectangular `clipToBounds` untouched.
  if (!box.borderRadiusSet || !box.clipOverflow) return;
  // `borderRadiusSet` is also true for an explicit all-zero `border-radius: 0`, which rounds
  // nothing. Only a genuinely rounded shape (an inscribed ellipse, or at least one non-zero
  // corner) needs the shaped mask; a zero-radius box keeps the cheaper rectangular clipToBounds.
  bool rounded = box.borderRadiusEllipse || box.borderRadiusTLPx > 0.0f ||
                 box.borderRadiusTRPx > 0.0f || box.borderRadiusBRPx > 0.0f ||
                 box.borderRadiusBLPx > 0.0f;
  if (!rounded) return;
  // `clipToBounds` is the marker that this layer is meant to clip. The fold path clears it after
  // baking the rounded image fill, and other paths never set it; in either case there is nothing
  // to reshape here.
  if (!layer->clipToBounds) return;
  // PAGX models a single mask per layer. If a CSS mask-image / clip-path already claimed it, keep
  // the rectangular overflow clip rather than silently dropping either effect, and warn.
  if (layer->mask != nullptr) {
    warn(
        "html: border-radius overflow clip combined with mask/clip-path; rounded corners not "
        "clipped");
    return;
  }

  // Build a mask shaped like the border-radius geometry (Ellipse for `50%`, a uniform rounded
  // Rectangle, or a per-corner Path) filled opaque white. Both the mask layer and the geometry
  // size to 100% of the masked layer, so the clip follows the laid-out box even when its size is
  // resolved by layout. A Contour mask reads only the shape's coverage, clipping descendants to
  // the rounded outline instead of the layer's rectangle.
  auto* maskLayer = _document->makeNode<Layer>();
  maskLayer->includeInLayout = false;
  maskLayer->percentWidth = 100.0f;
  maskLayer->percentHeight = 100.0f;
  maskLayer->contents.push_back(_layerBuilder->buildBackgroundGeometry(box));
  maskLayer->contents.push_back(_layerBuilder->buildSolidFill(Color{1.0f, 1.0f, 1.0f, 1.0f}));
  if (maskLayer->id.empty()) {
    maskLayer->id = _idAllocator->generateUnique("mask");
  }

  layer->mask = maskLayer;
  layer->maskType = MaskType::Contour;
  // The rounded mask now performs the clip; drop the rectangular scrollRect so it does not also
  // square off the corners the mask just rounded.
  layer->clipToBounds = false;
  // Layout-excluded child so it shares the masked layer's local coordinate origin and stays
  // reachable by the renderer's mask lookup (mirrors `applyMaskOrClip`).
  if (!layer->padding.isZero()) maskLayer->referencePadding = Padding{};
  layer->children.push_back(maskLayer);
}

float HTMLParserContext::resolveMaskPositionAxis(const std::string& token, float boxAxis,
                                                 float maskAxis) {
  if (token.empty() || token == "left" || token == "top") {
    return 0.0f;
  }
  if (token == "right" || token == "bottom") {
    return boxAxis - maskAxis;
  }
  if (token == "center") {
    return (boxAxis - maskAxis) / 2.0f;
  }
  float fraction = 0;
  if (ParseCssPercentage(token, fraction)) {
    return fraction * (boxAxis - maskAxis);
  }
  float px = _valueParser->parseAbsoluteLengthPx(token);
  return std::isnan(px) ? 0.0f : px;
}

void HTMLParserContext::applyMaskSizeAndPosition(Layer* maskLayer, const HTMLBoxAttributes& box,
                                                 float intrinsicW, float intrinsicH) {
  if (maskLayer == nullptr || !(intrinsicW > 0) || !(intrinsicH > 0)) return;
  float boxW = std::isnan(box.widthPx) ? _canvasWidth : box.widthPx;
  float boxH = std::isnan(box.heightPx) ? _canvasHeight : box.heightPx;

  // Resolve `mask-size` into the on-element pixel box, then divide by the intrinsic box to recover
  // the per-axis scale. A known intrinsic size resolves every form the sizing model accepts, so the
  // tile box is always usable here.
  auto tile = ResolveCssTileSize(box.maskSize, boxW, boxH, intrinsicW, intrinsicH, *_valueParser);
  // `contain` / `cover` cannot be resolved against a degenerate element box and come back as NaN;
  // writing that into the matrix would poison the whole mask, so keep the mask at its intrinsic
  // size instead (a zero-area element paints nothing either way).
  if (std::isnan(tile.first) || std::isnan(tile.second)) {
    return;
  }
  float scaleX = tile.first / intrinsicW;
  float scaleY = tile.second / intrinsicH;
  // Two empty tokens keep the `0 0` top-left default below.
  std::string posX;
  std::string posY;
  SplitPositionTokens(box.maskPosition, posX, posY);
  float tx = resolveMaskPositionAxis(posX, boxW, tile.first);
  float ty = resolveMaskPositionAxis(posY, boxH, tile.second);

  // Geometry sits in the intrinsic box anchored at the origin; scale about (0,0) then translate so
  // the mask lands where CSS positions it. Compose ahead of any transform the SVG import produced.
  Matrix transform = Matrix::Translate(tx, ty) * Matrix::Scale(scaleX, scaleY);
  maskLayer->matrix = transform * maskLayer->matrix;
}

HTMLBackgroundImage HTMLParserContext::resolveBackgroundImage(const std::string& value) {
  HTMLBackgroundImage result;
  auto src = ExtractCssUrl(value);
  if (src.empty()) return result;
  std::string svgContent;
  std::string source;
  if (resolveSvgSource(src, source, svgContent) && IsResolvableSvgSource(src, svgContent)) {
    if (source.empty() && svgContent.empty()) return result;
    auto intrinsic = imageIntrinsicSize(nullptr, nullptr, source, svgContent);
    result.intrinsicWidth = intrinsic.width;
    result.intrinsicHeight = intrinsic.height;
    result.intrinsicRatio = intrinsic.ratio;
    if (svgContent.empty()) result.svgSource = std::move(source);
    else
      result.svgContent = std::move(svgContent);
    return result;
  }
  if (_options.resourcePolicy != HTMLImporter::ResourcePolicy::TrustedLocal &&
      (IsExternalSvgSrc(src) || DeclaredDataUriMime(src) == "image/svg+xml"))
    return result;
  auto* image = registerImageResource(resolveImageSource(src));
  if (!image) return result;
  auto size = imageIntrinsicSize(nullptr, image, {}, {});
  result.intrinsicWidth = size.width;
  result.intrinsicHeight = size.height;
  auto* pattern = _document->makeNode<ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = ScaleMode::Stretch;
  // The tile geometry supplies the image's boundary. Clamp sampling inside it so bilinear
  // filtering does not mix transparent decal texels into the first/last source pixels.
  pattern->tileModeX = TileMode::Clamp;
  pattern->tileModeY = TileMode::Clamp;
  result.color = pattern;
  return result;
}

std::pair<int, int> HTMLParserContext::decodeImageNativeSize(const Image* image) {
  if (!image) return {0, 0};
  std::shared_ptr<tgfx::ImageCodec> codec;
  if (image->data && image->data->size() > 0) {
    auto data = tgfx::Data::MakeWithCopy(image->data->bytes(), image->data->size());
    codec = tgfx::ImageCodec::MakeFrom(std::move(data));
  } else if (!image->filePath.empty()) {
    if (IsDataUri(image->filePath)) {
      auto decoded = DecodeBase64DataURI(image->filePath);
      if (decoded && decoded->size() > 0) {
        auto data = tgfx::Data::MakeWithCopy(decoded->bytes(), decoded->size());
        codec = tgfx::ImageCodec::MakeFrom(std::move(data));
      }
    } else {
      codec = tgfx::ImageCodec::MakeFrom(image->filePath);
    }
  }
  if (!codec) return {0, 0};
  if (tgfx::OrientationSwapsWidthHeight(codec->orientation()))
    return {codec->height(), codec->width()};
  return {codec->width(), codec->height()};
}

Image* HTMLParserContext::registerImageResource(const std::string& imageSource) {
  warnIfUnsupportedImageSource(imageSource);
  return _imageResources->registerResource(imageSource);
}

void HTMLParserContext::warnIfUnsupportedImageSource(const std::string& imageSource) {
  bool isDataUri = IsDataUri(imageSource);
  std::string format = DeclaredDataUriMime(imageSource);
  if (format.empty() && !isDataUri) {
    // A file path / remote URL is read and decoded by the renderer itself, so there is no declared
    // media type to check here.
    return;
  }
  if (format.rfind("image/", 0) != 0) {
    // A missing or generic media type (`data:;base64,…` / `application/octet-stream`) leaves the
    // payload's own magic bytes as the only authority. Every pipeline that produces a data URI
    // labels it, so this is not a hot path and the payload can be decoded to name the format
    // precisely.
    auto data = DecodeBase64DataURI(imageSource);
    const char* sniffed = (data != nullptr && data->size() > 0)
                              ? DetectImageMime(data->bytes(), data->size())
                              : nullptr;
    format = sniffed != nullptr ? sniffed : "an unrecognised format";
  }
  if (IsSupportedImageMime(format.c_str())) {
    return;
  }
  warn("html: image source is " + format +
       ", outside the <Image> supported set (PNG/JPEG/WebP/GIF); it may not render on every "
       "platform");
}

std::string HTMLParserContext::restrictSvg(const std::string& content, const std::string& file) {
  if (_options.resourcePolicy == HTMLImporter::ResourcePolicy::TrustedLocal) return content;
  auto dom = file.empty()
                 ? XMLDOM::Make(reinterpret_cast<const uint8_t*>(content.data()), content.size())
                 : XMLDOM::MakeFromFile(file);
  auto root = dom ? dom->getRootNode() : nullptr;
  if (!root || ToLower(root->name) != "svg") return {};
  std::vector<std::shared_ptr<DOMNode>> pending = {root};
  while (!pending.empty()) {
    auto node = pending.back();
    pending.pop_back();
    for (auto& attr : node->attributes) {
      auto name = ToLower(attr.name);
      if (name != "href" && name != "xlink:href") continue;
      auto value = Trim(attr.value);
      if (value.empty() || value.front() == '#' || IsDataUri(attr.value)) continue;
      attr.value.clear();
      warn("html: external SVG resource omitted by resource policy");
    }
    for (auto child = node->firstChild; child; child = child->nextSibling) pending.push_back(child);
  }
  return _svgEmitter->serialize(root);
}

bool HTMLParserContext::resolveSvgSource(const std::string& src, std::string& file,
                                         std::string& content) {
  if (!IsSvgImportSource(src, &content)) return false;
  if (content.empty()) {
    file = resolveImageSource(src);
    if (file.empty()) return false;
  }
  if (_options.resourcePolicy != HTMLImporter::ResourcePolicy::TrustedLocal) {
    content = restrictSvg(content, file);
    file.clear();
    return !content.empty();
  }
  return true;
}

std::string HTMLParserContext::resolveImageSource(const std::string& src) const {
  auto resolved = _imageResources->resolveSource(src);
  if (resolved.empty() && !src.empty())
    _diagnostics->warn("html: external image omitted by resource policy");
  return resolved;
}

}  // namespace pagx
