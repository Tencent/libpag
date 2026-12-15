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

#include "pagx/html/importer/HTMLParserContext.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>
#include "pagx/FontConfig.h"
#include "pagx/LayoutContext.h"
#include "pagx/SystemFonts.h"
#include "pagx/html/importer/HTMLDetail.h"
#include "pagx/html/importer/HTMLSubsetTransformer.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/Text.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/CSSFontStyle.h"
#include "pagx/utils/FontFileLoader.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

using namespace pagx::html;

namespace {

// True when one of the element's own `@keyframes` animates `transform` off the layer plane: such a
// child only reaches 3D through the animation, so the static pose cannot decide whether the parent
// camera matters. The stops go through the same parser and the same flatness test as the poses
// themselves, so this can never classify a transform differently from the layer it describes.
bool Animates3DTransform(const std::unordered_map<std::string, html::CssKeyframesRule>& rules,
                         const HTMLStyleCascade::PropertyMap& style, HTMLValueParser& valueParser,
                         const HTMLTransformReference& reference) {
  std::vector<std::string> names = {};
  for (const char* property : {"animation-name", "animation"}) {
    const std::string value = LookupProperty(style, property);
    size_t start = 0;
    for (size_t i = 0; i <= value.size(); ++i) {
      if (i == value.size() || value[i] == ',' ||
          std::isspace(static_cast<unsigned char>(value[i]))) {
        if (i > start) {
          // `@keyframes` names keep their authored case (`HTMLStyleCascade` stores them verbatim),
          // so the reference must not be lower-cased here.
          names.push_back(Trim(value.substr(start, i - start)));
        }
        start = i + 1;
      }
    }
  }
  // Unbound local sink: parsing only answers a yes / no question here, so a stop that fails to parse
  // means "cannot decide" instead of adding a diagnostic the conversion never produced.
  HTMLDiagnosticSink silentDiagnostics(false);
  for (const auto& name : names) {
    const auto rule = rules.find(name);
    if (rule == rules.end()) {
      continue;
    }
    for (const auto& stop : rule->second.stops) {
      for (const auto& declaration : ParseStyleDeclarations(stop.declarations)) {
        if (ToLower(declaration.first) != "transform") {
          continue;
        }
        Matrix3D pose = {};
        if (ParseCssTransformList(declaration.second, valueParser, silentDiagnostics, &pose,
                                  reference.widthPx, reference.heightPx,
                                  ZeroScale::ClampToEpsilon) &&
            !IsFlatTransform(pose)) {
          return true;
        }
      }
    }
  }
  return false;
}

bool SubtreePosesOffThePlane(const std::shared_ptr<DOMNode>& parent, HTMLStyleCascade* cascade,
                             HTMLValueParser& valueParser, HTMLDiagnosticSink& diagnostics,
                             int depth) {
  if (parent == nullptr || depth >= MAX_HTML_RECURSION_DEPTH) {
    return false;
  }
  for (auto child = parent->getFirstChild(); child; child = child->getNextSibling()) {
    if (child->type != DOMNodeType::Element) {
      continue;
    }
    const auto& style = cascade->getResolvedStyle(child);
    const HTMLTransformReference reference = cascade->getTransformReferenceSize(child);
    const std::string transform = Trim(LookupProperty(style, "transform"));
    if (!transform.empty()) {
      Matrix3D pose = {};
      if (ParseCssTransformList(transform, valueParser, diagnostics, &pose, reference.widthPx,
                                reference.heightPx) &&
          !IsFlatTransform(pose)) {
        return true;
      }
    }
    if (Animates3DTransform(cascade->keyframes(), style, valueParser, reference)) {
      return true;
    }
    if (SubtreePosesOffThePlane(child, cascade, valueParser, diagnostics, depth + 1)) {
      return true;
    }
  }
  return false;
}

// True when any descendant of `element` poses off the z = 0 plane, statically or through a keyframe
// track. A `preserve-3d` layer forwards its parent's camera to those poses in CSS, so a camera that
// cannot be wrapped there is lost for the whole subtree, not only for this element.
bool SubtreePosesOffThePlane(const std::shared_ptr<DOMNode>& element, HTMLStyleCascade* cascade,
                             HTMLValueParser& valueParser) {
  HTMLDiagnosticSink silentDiagnostics(false);
  return SubtreePosesOffThePlane(element, cascade, valueParser, silentDiagnostics, 0);
}

// Single mapping point between `HTMLImporter::Options` and `HTMLSubsetTransformer::Options`.
// All importer-controlled transformer behaviour funnels through here so adding a new shared
// option only edits one location instead of being mirrored at every parseDOM() call site.
HTMLSubsetTransformer::Options DeriveTransformerOptions(const HTMLImporter::Options& opts) {
  HTMLSubsetTransformer::Options result = {};
  result.strict = opts.strict;
  result.preserveUnknownElements = opts.preserveUnknownElements;
  result.canvasWidth = opts.targetWidth;
  result.canvasHeight = opts.targetHeight;
  result.inferFlexFromAbsolute = opts.inferFlexFromAbsolute;
  return result;
}

// True when an `alpha` channel ever drops below 1 (a fade-in from 0 or a fade-out toward 0). Such
// an animation drives the layer's group opacity below 1 at some point, isolating it into an
// offscreen surface that breaks descendant backdrop-filter sampling.
bool AlphaChannelDipsBelowOne(const Channel* channel) {
  if (channel == nullptr || channel->name != "alpha" ||
      channel->valueType() != ChannelValueType::Float) {
    return false;
  }
  const auto* typed = static_cast<const TypedChannel<float>*>(channel);
  for (const auto& kf : typed->keyframes) {
    if (kf.value < 1.0f - 1e-3f) {
      return true;
    }
  }
  return false;
}

// Recursively strips `BackgroundBlurStyle` from `layer` and its descendants once `ancestorFades`
// (or the layer's own id) marks the subtree as living under an animated-opacity group. Returns the
// number of styles removed.
size_t StripBackdropBlurUnderFade(Layer* layer, const std::unordered_set<std::string>& fadingIds,
                                  bool ancestorFades) {
  if (layer == nullptr) {
    return 0;
  }
  const bool fades = ancestorFades || (!layer->id.empty() && fadingIds.count(layer->id) > 0);
  size_t removed = 0;
  if (fades && !layer->styles.empty()) {
    auto& styles = layer->styles;
    auto it = std::remove_if(styles.begin(), styles.end(), [](const LayerStyle* ls) {
      return ls != nullptr && ls->nodeType() == NodeType::BackgroundBlurStyle;
    });
    removed += static_cast<size_t>(std::distance(it, styles.end()));
    styles.erase(it, styles.end());
  }
  for (auto* child : layer->children) {
    removed += StripBackdropBlurUnderFade(child, fadingIds, fades);
  }
  return removed;
}

// One parent-facing layout anchor and the delta that re-expresses it in a translated container.
struct AnchorTranslation {
  float* anchor;
  float delta;
};

// Re-expresses every parent-facing anchor of `child` in the coordinate space of a container that
// replaced the box the child was authored against. Layout reads the anchors the same way in both
// boxes, so the child keeps its authored rect when the near edges (measured from the start edge)
// move by `-offset`, the far edges (measured from the end edge) move by `+offset`, and the centre
// offsets move with the near edges. Percent sizes and the container's reference extent are
// untouched, so the resolved width / height stay the same. A NaN anchor stays NaN: a constraint the
// author never wrote must not gain a value from this translation.
void TranslateParentAnchors(Layer* child, const Point& offset) {
  const AnchorTranslation translations[] = {
      {&child->left, -offset.x}, {&child->centerX, -offset.x}, {&child->right, offset.x},
      {&child->top, -offset.y},  {&child->centerY, -offset.y}, {&child->bottom, offset.y}};
  for (const auto& translation : translations) {
    if (std::isfinite(*translation.anchor)) {
      *translation.anchor += translation.delta;
    }
  }
}

}  // namespace

//==================================================================================================
// HTMLParserContext: top-level traversal
//==================================================================================================

void HTMLParserContext::RecordFontFallbacksThunk(void* userData,
                                                 const std::vector<std::string>& chain) {
  static_cast<HTMLParserContext*>(userData)->recordFontFallbacks(chain);
}

bool HTMLParserContext::IsFontFamilyAvailableThunk(void* userData, const std::string& family) {
  return static_cast<HTMLParserContext*>(userData)->isFontFamilyAvailable(family);
}

void HTMLParserContext::ResolveFontFaceNamesThunk(void* userData, std::string& family,
                                                  std::string& style, const CSSFontStyle& request) {
  static_cast<HTMLParserContext*>(userData)->resolveFontFaceNames(family, style, request);
}

HTMLParserContext::HTMLParserContext(const HTMLImporter::Options& options) : _options(options) {
  _diagnostics = std::make_unique<HTMLDiagnosticSink>(_options.strict);
  _idAllocator = std::make_unique<HTMLIdAllocator>();
  _valueParser = std::make_unique<HTMLValueParser>(*_diagnostics, _canvasWidth, _canvasHeight);
  _imageResources = std::make_unique<HTMLImageResources>(*_idAllocator);
  _svgEmitter = std::make_unique<HTMLInlineSvgEmitter>();
  _styleCascade = std::make_unique<HTMLStyleCascade>(*_diagnostics, *_valueParser);
  _styleCascade->setFontReplacements(_options.fontReplacements);
  _animationBuilder =
      std::make_unique<HTMLAnimationBuilder>(*_diagnostics, *_valueParser, *_idAllocator);
  _layerBuilder =
      std::make_unique<HTMLLayerBuilder>(*_diagnostics, *_valueParser, *_svgEmitter, *_idAllocator);
  _textFragmentBuilder = std::make_unique<HTMLTextFragmentBuilder>(
      *_diagnostics, *_valueParser, *_layerBuilder, *_styleCascade, *_idAllocator);
  // Forward cascade-discovered font-family chains into the document-wide fallback pool.
  _styleCascade->setFontFallbackSink(&HTMLParserContext::RecordFontFallbacksThunk, this);
  // Let the cascade pick the first *resolvable* family from each font-family stack, so a leading
  // family the renderer can't resolve (e.g. the hidden "SF Mono" system font) doesn't get written
  // to `Text::fontFamily` and silently substituted with a mismatched proportional default.
  _styleCascade->setFontAvailabilitySink(&HTMLParserContext::IsFontFamilyAvailableThunk, this);
  // Rewrite the resolved family/style pair to the spelling the platform resolves it to, so the
  // exported PAGX can be looked up by name outside this process.
  _styleCascade->setFontFaceNameSink(&HTMLParserContext::ResolveFontFaceNamesThunk, this);
  // The byte/string entry points have no implicit anchor for relative `<img src>` paths;
  // honour the caller-supplied base path here. The file entry point overrides this with
  // the input file's parent directory.
  if (!_options.basePath.empty()) {
    _imageResources->setBasePath(_options.basePath);
  }
}

bool HTMLParserContext::isFontFamilyAvailable(const std::string& family) {
  if (family.empty()) {
    return false;
  }
  // Two matching rules are used on purpose. Registered/embedded fonts must resolve exactly the
  // way `LayoutContext` resolves them, so honour them first via `containsFamily` (exact string
  // match) — loosening this would claim availability the renderer can't actually deliver. System
  // fonts, in contrast, are resolved by the platform font manager, which silently substitutes a
  // default face for an unknown name (on some platforms `MakeFromName` never returns null) and
  // may report the same family under a differently-spaced spelling; there we compare with the
  // spacing/case-insensitive `SystemFonts::FontNamesMatch` and treat the family as available only
  // when the resolved typeface's family matches the request — i.e. no substitution happened.
  //
  // The registered branch is checked *before* the cache and against the exact `family` string.
  // `containsFamily` is a cheap in-memory scan, and its result depends on the exact spelling, so
  // it must not be served from — or written to — the spacing/case-insensitive cache below: two
  // variants sharing a normalised key can disagree on the exact match (only one is registered),
  // and caching one variant's verdict under the shared key would wrongly answer the other.
  // Web font families follow the same exact-match rule, since layout registers them the same way.
  if (_webFontFamilies.count(family) > 0) {
    return true;
  }
  if (_document != nullptr && _document->fontConfig().containsFamily(family)) {
    return true;
  }
  // Only the system-font probe is cached, keyed on the normalised name so spelling/spacing
  // variants of the same CSS family ("SF Mono" / "sf  mono") share one entry and touch the
  // platform font manager at most once. This is safe because the probe itself compares with the
  // same spacing/case-insensitive rule, so all variants of a key genuinely share one verdict.
  std::string cacheKey = SystemFonts::NormalizeFontName(family);
  auto cached = _fontAvailabilityCache.find(cacheKey);
  if (cached != _fontAvailabilityCache.end()) {
    return cached->second;
  }
#ifdef PAG_BUILD_FOR_WEB
  // Browser font availability cannot be probed synchronously. WebTypeface echoes any family name.
  bool available = false;
#else
  auto typeface = SystemFonts::ResolveTypeface(family, "Regular");
  bool available =
      typeface != nullptr && SystemFonts::FontNamesMatch(family, typeface->fontFamily());
#endif
  _fontAvailabilityCache.emplace(std::move(cacheKey), available);
  return available;
}

void HTMLParserContext::resolveFontFaceNames(std::string& family, std::string& style,
                                             const CSSFontStyle& request) {
  if (family.empty()) {
    return;
  }
  // A family carried by a loaded `@font-face` file is registered by the layout under the authored
  // CSS name, and the cascade already labelled the text with the face that file provides. Resolving
  // it against the document's registered faces would overwrite that label with the registration
  // style key — a family whose only file is a 700 face would lose the weight the request just
  // raised to it, and a variable face would collapse onto one of its registered instances.
  if (_webFontFamilies.count(family) > 0) {
    return;
  }
  // The cache is keyed on the exact pair rather than a case-insensitive normalisation: the style
  // half of the platform lookup is case-sensitive on some backends, so spelling variants of one
  // family can genuinely resolve to different faces.
  std::string cacheKey = family + "\n" + style;
  auto cached = _fontFaceNameCache.find(cacheKey);
  if (cached != _fontFaceNameCache.end()) {
    family = cached->second.first;
    style = cached->second.second;
    return;
  }
  std::string resolvedFamily = family;
  std::string resolvedStyle = style;
  if (_document && _document->fontConfig().containsFamily(family)) {
    // Return the registration key, not the physical font's name: aliases are document-local.
    LayoutContext context(&_document->fontConfig());
    context.matchTypeface(family, request, &resolvedStyle);
    _fontFaceNameCache.emplace(cacheKey, std::make_pair(family, resolvedStyle));
    style = std::move(resolvedStyle);
    return;
  }
  auto typeface = SystemFonts::MatchTypeface(family, request);
  // A family mismatch means the platform substituted a different face, so the authored name is
  // kept instead of baking the substitution into the exported document.
  if (typeface != nullptr && SystemFonts::FontNamesMatch(family, typeface->fontFamily())) {
    resolvedFamily = typeface->fontFamily();
    // Report the face style the platform actually picked, including when the request carried no
    // style at all. The text-leaf exits substitute "Regular" for an empty style, but a family need
    // not ship a Regular face (macOS "DIN Alternate" only has Bold), and the substituted name would
    // then resolve nowhere. An empty style from the platform keeps the authored value.
    if (!typeface->fontStyle().empty()) {
      resolvedStyle = typeface->fontStyle();
    }
  }
  _fontFaceNameCache.emplace(std::move(cacheKey), std::make_pair(resolvedFamily, resolvedStyle));
  family = std::move(resolvedFamily);
  style = std::move(resolvedStyle);
}

std::shared_ptr<PAGXDocument> HTMLParserContext::parseFile(const std::string& filePath) {
  auto dom = XMLDOM::MakeFromFile(filePath);
  if (!dom) {
    return nullptr;
  }
  _imageResources->setBasePath(DirectoryOf(filePath));
  return parseDOM(dom);
}

std::shared_ptr<PAGXDocument> HTMLParserContext::parse(const uint8_t* data, size_t length) {
  if (!data || length == 0) {
    return nullptr;
  }
  auto dom = XMLDOM::Make(data, length);
  if (!dom) {
    return nullptr;
  }
  return parseDOM(dom);
}

std::shared_ptr<PAGXDocument> HTMLParserContext::parseDOM(const std::shared_ptr<XMLDOM>& dom) {
  auto root = dom->getRootNode();
  if (!root) {
    return nullptr;
  }
  LowercaseTagsInPlace(root);
  if (root->name != "html") {
    return nullptr;
  }

  // Run the subset transformer as a pre-pass so the remainder of this routine only ever sees
  // subset-compliant HTML. The transformer mutates `root` in place; diagnostics are forwarded
  // through `_diagnostics` so they end up on PAGXDocument::errors once the document exists.
  if (_options.autoNormalize) {
    auto transformOptions = DeriveTransformerOptions(_options);
    // Current-state snapshots already contain measured positions. Inferring responsive flex
    // from them can move scrolled/fixed/overlapping content away from the captured state.
    for (auto node = root->getFirstChild(); node; node = node->getNextSibling()) {
      if (node->name != "body") continue;
      for (const auto& attr : node->attributes) {
        if (attr.name == "data-pagx-capture-mode" && attr.value == "current-state") {
          transformOptions.inferFlexFromAbsolute = false;
        }
      }
    }
    auto report = HTMLSubsetTransformer::Transform(root, transformOptions);
    for (auto& diag : report.diagnostics) {
      std::string formatted = diag.message;
      if (!diag.code.empty()) {
        formatted += " [" + diag.code + "]";
      }
      _diagnostics->warn(formatted);
    }
    if (!report.ok) {
      _diagnostics->flagHardError();
      return nullptr;
    }
  }

  // Find <head> and <body>.
  std::shared_ptr<DOMNode> head = nullptr;
  std::shared_ptr<DOMNode> body = nullptr;
  auto child = root->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "head" && !head) {
        head = child;
      } else if (child->name == "body" && !body) {
        body = child;
      } else {
        warn("html: element '" + child->name + "' at root is not allowed; skipped");
      }
    }
    child = child->getNextSibling();
  }
  if (!body) {
    hardError("html: missing <body>");
    return nullptr;
  }

  // Collect <style> rules from <head> BEFORE canvas-size resolution: the body's width/height
  // may live in a class rule, and resolveCanvasSize() routes through getResolvedStyle() which
  // depends on _cssClassRules / _cssElementRules being populated.
  if (head) {
    _styleCascade->collectStyles(head);
  }

  // Resolve the canvas size. Without one we cannot make a usable document, so this is a
  // hard error: any diagnostics queued up to this point are lost (the public Parse()
  // contract surfaces failure via a nullptr return).
  float canvasW = 0;
  float canvasH = 0;
  if (!resolveCanvasSize(body, canvasW, canvasH)) {
    hardError("html: failed to determine canvas size");
    return nullptr;
  }
  _canvasWidth = canvasW;
  _canvasHeight = canvasH;
  _document = PAGXDocument::Make(canvasW, canvasH);

  // Seed the document's font registry from the caller-supplied FontConfig before any
  // discovery happens, so registered typefaces and pre-configured fallbacks are in place
  // when `flushFontFallbacksToDocument()` later layers the CSS-discovered family names on
  // top as additional deferred fallbacks.
  if (_options.fontConfig != nullptr) {
    _document->fontConfig() = *_options.fontConfig;
  }

  // Now that the document exists, flush any diagnostics buffered before its creation.
  _diagnostics->bindDocument(_document.get());
  _valueParser->bindDocument(_document.get());
  _imageResources->bindDocument(_document.get());
  _layerBuilder->bindDocument(_document.get());
  _layerBuilder->setBackgroundImageResolver(
      [this](const std::string& value) { return resolveBackgroundImage(value); });
  _textFragmentBuilder->bindDocument(_document.get());
  _animationBuilder->bindDocument(_document.get());
  _animationBuilder->setKeyframes(&_styleCascade->keyframes());
  loadWebFontFiles();

  // Title -> data-title on the document (PAGX has no top-level title node; the
  // exporter writes data-* on the root <pagx>).
  if (head) {
    auto titleNode = head->getFirstChild("title");
    if (titleNode) {
      auto textNode = titleNode->getFirstChild();
      if (textNode && textNode->type == DOMNodeType::Text) {
        _document->customData["title"] = Trim(textNode->name);
      }
    }
  }

  _idAllocator->collectAll(root, *_diagnostics);

  // HTMLExporter hoists shared paint servers (gradients/patterns/clip paths) into a hidden
  // top-level `<svg><defs>` and references them by id from many sibling `<svg>`s. Each inline
  // `<svg>` becomes an independent import directive, so index those shared defs now and inject
  // the ones each `<svg>` references into it during conversion.
  _svgEmitter->collectSharedDefs(root);

  Layer* bodyLayer = convertBody(body, canvasW, canvasH);
  if (_diagnostics->hadHardError()) {
    return nullptr;
  }
  if (bodyLayer) {
    _document->layers.push_back(bodyLayer);
  }
  finishImageLayouts();
  // Plan a provisional nonnegative origin before generating keyframes or fill-mode baselines. SVG
  // shapes and ordinary elements can belong to the same timing group. Discarded candidates may
  // affect this origin; finalizeTiming corrects it after the playable objects have been emitted.
  for (auto& entry : _pendingAnimations) {
    _animationBuilder->prepareTiming(_styleCascade->getResolvedStyle(entry.element), false);
  }
  for (auto& shape : _pendingSvgShapeAnimations) {
    _animationBuilder->prepareTiming(shape.style, true);
  }
  // Build PAGX animations for every recorded animated element now that the full layer tree
  // (including the semantic paints bound to color channels) exists. See spec §13.
  for (auto& entry : _pendingAnimations) {
    const auto& style = _styleCascade->getResolvedStyle(entry.element);
    auto paints = _layerBuilder->paintTargets(entry.layer);
    paints.text = _textFragmentBuilder->animatedTextColor(entry.element.get());
    _animationBuilder->buildForElement(style, entry.layer, paints,
                                       _styleCascade->getTransformReferenceSize(entry.element));
  }
  // Inline-SVG shape animations (`fill` / `stroke` / `stroke-dashoffset` on `<path>` etc.). Their
  // painter nodes are synthesised by the SVG importer during resolve, so the emitted objects target
  // the derived painter ids by string; the nodes materialise (with those ids) before export.
  for (auto& shape : _pendingSvgShapeAnimations) {
    _animationBuilder->buildForInlineSvgShape(shape.style, shape.shapeTargetId,
                                              shape.rotationTargetId, shape.fillTargetId,
                                              shape.strokeTargetId, shape.dashScale);
  }
  _animationBuilder->finalizeTiming();
  coalesceAnimations();
  buildAnimationStateMachine();
  suppressBackdropBlurUnderOpacityFade();
  flushFontFallbacksToDocument();
  return _document;
}

void HTMLParserContext::coalesceAnimations() {
  if (!_document || _document->animations.size() < 2) {
    return;
  }
  // First animation of each group becomes the group leader and keeps its id; later animations in
  // the same group have their objects appended to the leader and are dropped from the list.
  // Leaders are scanned linearly because a page has only a handful of distinct timings even when
  // it animates hundreds of elements. Order is preserved so the resulting `<Animations>` block
  // still follows document order.
  //
  // Once animations group by their original (unshifted) end time, frame rate and loop mode.
  // Infinite (Loop / PingPong) animations group by (cycle, frameRate, loop). Negative delays shift
  // the origin of each group before emission, so matching members have the same frame 0; the
  // merged duration is the latest shifted end among them. Each member pauses from the shared
  // origin to its first keyframe, and from its last keyframe to the shared end.
  std::vector<Node*> coalesced;
  coalesced.reserve(_document->animations.size());
  // Only `leaders` and `leaderLengths` have matching indices; `coalesced` can also contain
  // non-animation timelines (e.g. state machines), which never participate in coalescing.
  std::vector<Animation*> leaders;
  std::vector<Frame> leaderLengths;
  for (auto* node : _document->animations) {
    if (node == nullptr) {
      continue;
    }
    if (node->nodeType() != NodeType::Animation) {
      coalesced.push_back(node);
      continue;
    }
    auto* anim = static_cast<Animation*>(node);
    Frame length = _animationBuilder->coalescingLength(anim);
    Animation* group = nullptr;
    for (size_t index = 0; index < leaders.size(); index++) {
      auto* leader = leaders[index];
      if (leaderLengths[index] == length && leader->loop == anim->loop &&
          std::fabs(leader->frameRate - anim->frameRate) < 1e-6f) {
        group = leader;
        break;
      }
    }
    if (group == nullptr) {
      coalesced.push_back(anim);
      leaders.push_back(anim);
      leaderLengths.push_back(length);
      continue;
    }
    group->duration = std::max(group->duration, anim->duration);
    for (auto* obj : anim->objects) {
      group->objects.push_back(obj);
    }
    anim->objects.clear();
  }
  _document->animations = std::move(coalesced);
}

void HTMLParserContext::buildAnimationStateMachine() {
  if (!_document) {
    return;
  }
  std::vector<Animation*> animations;
  for (auto* node : _document->animations) {
    if (node != nullptr && node->nodeType() == NodeType::Animation) {
      auto* animation = static_cast<Animation*>(node);
      // Empty animations are not exported, so they must not be referenced by the generated state
      // machine either. The builder normally filters them earlier; keep this guard so the graph
      // remains valid if a future optimization empties an animation before this pass.
      if (!animation->objects.empty()) {
        animations.push_back(animation);
      }
    }
  }
  if (animations.size() < 2) {
    return;
  }

  // PAGStateMachine advances its StateRegions in parallel. Give each independent HTML animation
  // one always-active region, then place the state machine first so PAGScene::getDefaultTimeline()
  // returns it. This preserves each Animation's own duration, delay and loop mode while exposing a
  // single playback driver to viewers and other hosts.
  auto* stateMachine =
      _document->makeNode<StateMachine>(_idAllocator->generateUnique("htmlAnimations"));
  for (size_t index = 0; index < animations.size(); index++) {
    auto* region = _document->makeNode<StateRegion>();
    region->name = "animation" + std::to_string(index);
    region->initialState = "playing";

    auto* state = _document->makeNode<AnimationState>();
    state->name = region->initialState;
    state->animationId = animations[index]->id;
    region->states.push_back(state);
    stateMachine->regions.push_back(region);
  }
  _document->animations.insert(_document->animations.begin(), stateMachine);
}

void HTMLParserContext::suppressBackdropBlurUnderOpacityFade() {
  if (!_document) {
    return;
  }
  // Gather the ids of every layer whose opacity is animated below 1 at some point in the timeline.
  std::unordered_set<std::string> fadingIds;
  for (const auto* node : _document->animations) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    const auto* anim = static_cast<const Animation*>(node);
    for (const auto* obj : anim->objects) {
      if (obj == nullptr || obj->target.empty()) {
        continue;
      }
      for (const auto* ch : obj->channels) {
        if (AlphaChannelDipsBelowOne(ch)) {
          fadingIds.insert(obj->target);
          break;
        }
      }
    }
  }
  if (fadingIds.empty()) {
    return;
  }
  size_t removed = 0;
  for (auto* root : _document->layers) {
    removed += StripBackdropBlurUnderFade(root, fadingIds, /*ancestorFades=*/false);
  }
  if (removed > 0) {
    warn("html: dropped " + std::to_string(removed) +
         " backdrop-filter blur(s) under an animated-opacity group; PAGX isolates such groups into "
         "an offscreen surface and cannot sample the page behind them, which would tint the box "
         "with its own colour instead of blurring the backdrop "
         "(subset:backdrop-blur-dropped-under-opacity-fade)");
  }
}

void HTMLParserContext::recordFontFallbacks(const std::vector<std::string>& chain) {
  for (auto& name : chain) {
    if (name.empty()) continue;
    if (_fallbackFamilyNameSet.insert(name).second) {
      _fallbackFamilyNames.push_back(name);
    }
  }
}

void HTMLParserContext::flushFontFallbacksToDocument() {
  if (!_document) return;
  auto& cfg = _document->fontConfig();
  for (auto& name : _fallbackFamilyNames) {
    // Style is fixed to "Regular": LayoutContext's user-fallback path matches by family
    // name only (style is ignored for per-glyph fallback), so registering a single
    // deferred record per family is sufficient.
    cfg.addFallbackFont(/*path=*/std::string(), /*ttcIndex=*/0, name, "Regular");
  }
}

// Inline font bytes are registered for import-time font matching and layout.
static bool IsInlineFontSource(const std::string& source) {
  return ToLower(source.substr(0, 5)) == "data:";
}

// Import-time registration reads local files; remote URLs require browser capture.
static bool IsLocalFontSource(const std::string& source) {
  return !IsInlineFontSource(source) && source.find("://") == std::string::npos;
}

void HTMLParserContext::registerMappedFontAliases(const void* bytes, size_t length) {
  if (_options.fontReplacements.empty()) return;
  auto faces = MakeTypefacesFromBytes(bytes, length);
  for (size_t faceIndex = 0; faceIndex < faces.size(); faceIndex++) {
    auto index = static_cast<int>(faceIndex);
    auto& face = faces[faceIndex];
    for (const auto& replacement : _options.fontReplacements) {
      if (!SystemFonts::FontNamesMatch(replacement.targetFamily, face->fontFamily()) ||
          !SystemFonts::FontNamesMatch(replacement.targetStyle, face->fontStyle())) {
        continue;
      }
      // A caller's canonical spelling must resolve to the same face without renaming the output.
      _document->fontConfig().registerFont(bytes, length, index, replacement.targetFamily,
                                           replacement.targetStyle);
      _document->fontConfig().addFallbackFont(bytes, length, index, replacement.targetFamily,
                                              replacement.targetStyle);
    }
  }
}

void HTMLParserContext::loadWebFontFiles() {
  const auto& fontFaces = _styleCascade->fontFaces();
  for (size_t index = 0; index < fontFaces.size(); index++) {
    const auto& rule = fontFaces[index];
    bool registered = false;
    for (const auto& source : rule.sources) {
      if (IsInlineFontSource(source)) {
        auto bytes = DecodeBase64DataURI(source);
        if (bytes == nullptr) {
          warn("html: @font-face '" + rule.family +
               "' inlined source is not a base64 data URI; skipped "
               "(subset:font-face-unloadable)");
          continue;
        }
        if (!_textFragmentBuilder->registerFontData(rule.family, *bytes)) {
          warn("html: @font-face '" + rule.family +
               "' inlined font bytes hold no usable face; skipped "
               "(subset:font-face-unloadable)");
          continue;
        }
        registerMappedFontAliases(bytes->data(), bytes->size());
        registered = true;
        break;
      }
      if (!IsLocalFontSource(source)) {
        continue;
      }
      auto path = _imageResources->resolveSource(source);
      if (!_textFragmentBuilder->registerFontFile(rule.family, path)) {
        warn("html: @font-face '" + rule.family + "' source '" + path +
             "' cannot be loaded as a font; skipped (subset:font-face-unloadable)");
        continue;
      }
      if (!_options.fontReplacements.empty()) {
        auto bytes = tgfx::Data::MakeFromFile(path);
        if (bytes != nullptr) registerMappedFontAliases(bytes->data(), bytes->size());
      }
      registered = true;
      break;
    }
    if (!registered) {
      warn("html: @font-face '" + rule.family +
           "' has no loadable font source; text using it falls back to other fonts "
           "(subset:font-face-no-local-source)");
      continue;
    }
    // Layout resolves registered fonts by the exact (family, style) key, so the set has to carry
    // the CSS name the rule declares rather than the family stored inside the file: a page may
    // alias a face (`MaShanZheng` for a file whose family is "Ma Shan Zheng"), and only the
    // authored name ever appears in a Text's fontFamily.
    _webFontFamilies.insert(rule.family);
    // Only a rule whose source loaded describes a face the text can render with, so only it may
    // redirect the exported weight/style to the face it declares.
    _styleCascade->markFontFaceUsable(index);
  }
}

//==================================================================================================
// Diagnostics — short forwarders to `_diagnostics`, kept for the very common warn/hardError
// call sites where the unique_ptr-deref boilerplate would dominate the surrounding code.
//==================================================================================================

void HTMLParserContext::warn(const std::string& message) {
  _diagnostics->warn(message);
}

void HTMLParserContext::hardError(const std::string& message) {
  _diagnostics->hardError(message);
}

//==================================================================================================
// Canvas size resolution
//==================================================================================================

bool HTMLParserContext::resolveCanvasSize(const std::shared_ptr<DOMNode>& body, float& outW,
                                          float& outH) {
  bool haveTarget = !std::isnan(_options.targetWidth) && !std::isnan(_options.targetHeight);
  // Reuse getResolvedStyle so the body's resolved property map is parsed once and cached
  // for later computeBoxAttributes() in convertBody. This also means class rules and element rules
  // (collected just before this call) participate in canvas-size resolution.
  const auto& props = _styleCascade->getResolvedStyle(body);
  float bodyW = _valueParser->parseAbsoluteLengthPx(LookupProperty(props, "width"));
  float bodyH = _valueParser->parseAbsoluteLengthPx(LookupProperty(props, "height"));
  bool haveBody = !std::isnan(bodyW) && !std::isnan(bodyH) && bodyW > 0 && bodyH > 0;

  if (haveTarget && (!haveBody || !_options.preferBodySize)) {
    outW = _options.targetWidth;
    outH = _options.targetHeight;
    return true;
  }
  if (haveBody) {
    outW = bodyW;
    outH = bodyH;
    return true;
  }
  return false;
}

//==================================================================================================
// ID assignment with animation registration hook.
//==================================================================================================

void HTMLParserContext::assignElementId(Layer* layer, const std::shared_ptr<DOMNode>& element) {
  // Known limitation, deliberately not fixed here: the allocator writes `Layer::id` and leaves the
  // document's id index (`PAGXDocument::registerNode` / `findNode`) to their existing maintainers. An
  // `Animation` target is resolved through that index, so a target the index never learned about is
  // skipped: the runtime plays the animations it can resolve and leaves the rest at their
  // pre-animation state.
  // The CLI and the eval harness render through the serialized form, where
  // `PAGXImporter::FromXML` builds the index, and the rendering tests below round-trip for the same
  // reason. Completing the registration belongs to the index maintenance itself rather than to this
  // camera work, so it stays out of this PR.
  _idAllocator->assign(layer, element);
  // Record elements that declare an animation so PAGX animations can be emitted once the whole
  // tree is built. Cheap lookup: the resolved style is cached by the cascade.
  if (layer != nullptr && element != nullptr) {
    const auto& style = _styleCascade->getResolvedStyle(element);
    if (style.count("animation") > 0 || style.count("animation-name") > 0) {
      _pendingAnimations.push_back({element, layer});
    }
  }
}

void HTMLParserContext::appendElementChild(Layer* parent, Layer* child,
                                           const std::shared_ptr<DOMNode>& element,
                                           const HTMLBoxAttributes& box) {
  _layerBuilder->appendCSSChild(parent, child, box);
  auto pending = _pendingChildCamera.find(element.get());
  if (pending == _pendingChildCamera.end()) return;
  const auto& entry = pending->second;
  parent->children.back() = wrapInCameraLayer(parent, child, element, entry.camera,
                                              entry.referenceWidthPx, entry.referenceHeightPx);
  _pendingChildCamera.erase(pending);
}

// Places `child` inside a layer that carries the parent camera at the parent's `perspective-origin`.
// The child keeps its own (un-projected) pose; only its layout anchors change, so the composition
// stays `T(origin) * P * T(-origin) * T(child) * pose`, i.e. CSS's order.
Layer* HTMLParserContext::wrapInCameraLayer(Layer* parent, Layer* child,
                                            const std::shared_ptr<DOMNode>& element,
                                            const HTMLParentCamera& camera, float referenceWidthPx,
                                            float referenceHeightPx) {
  if (child == nullptr || !camera.HasOrigin()) {
    return child;
  }
  // A child is positioned when it has any anchor on each axis, not only a leading one: `right` /
  // `bottom` are authored just as often (corner badges, `right: 0` decorations) and
  // `TranslateParentAnchors` already shifts them the other way, so excluding them dropped a
  // projection that used to work.
  const bool hasHorizontalAnchor =
      std::isfinite(child->left) || std::isfinite(child->centerX) || std::isfinite(child->right);
  const bool hasVerticalAnchor =
      std::isfinite(child->top) || std::isfinite(child->centerY) || std::isfinite(child->bottom);
  const bool positioned = !child->includeInLayout && hasHorizontalAnchor && hasVerticalAnchor;
  const bool flowAtPaddingOrigin =
      parent->layout == LayoutMode::None && child->includeInLayout && std::isnan(child->left) &&
      std::isnan(child->right) && std::isnan(child->top) && std::isnan(child->bottom) &&
      std::isnan(child->centerX) && std::isnan(child->centerY) && std::isfinite(referenceWidthPx) &&
      std::isfinite(referenceHeightPx);
  if (!positioned && !flowAtPaddingOrigin) {
    warnUnprojectedParentCamera(element);
    return child;
  }
  if (flowAtPaddingOrigin) {
    // Non-flex constraint layout puts an unpositioned child at the padding origin. The wrapper
    // takes its sizing slot, so percentages are allocated once against the original parent rather
    // than against an intermediate, rounded 100% reference. Each branch keeps its own 3D context.
    const Point origin = {camera.localOrigin.x - std::round(parent->padding.left),
                          camera.localOrigin.y - std::round(parent->padding.top)};
    Matrix3D projection = {};
    projection.setRowColumn(0, 2, -origin.x / camera.distancePx);
    projection.setRowColumn(1, 2, -origin.y / camera.distancePx);
    projection.setRowColumn(3, 2, -1.0f / camera.distancePx);
    if (!IsInvertibleMatrix3D(projection)) {
      warnUnprojectedParentCamera(element);
      return child;
    }
    auto* wrapper = _document->makeNode<Layer>();
    wrapper->width = child->width;
    wrapper->height = child->height;
    wrapper->percentWidth = child->percentWidth;
    wrapper->percentHeight = child->percentHeight;
    child->percentWidth = std::isnan(wrapper->percentWidth) ? NAN : 100.0f;
    child->percentHeight = std::isnan(wrapper->percentHeight) ? NAN : 100.0f;
    wrapper->preserve3D = true;
    wrapper->matrix3D = projection;
    wrapper->children.push_back(child);
    return wrapper;
  }
  if (!std::isfinite(referenceWidthPx) || !std::isfinite(referenceHeightPx)) {
    // The wrapper doubles as the child's containing block, so it needs the declaring box's size.
    // `perspective-origin: 0 0` can resolve while the box size does not (`width: auto`), and a NaN
    // sized wrapper collapses every percentage / `right` / `bottom` inside it. Skip the wrapper and
    // report instead of silently mis-sizing the subtree.
    warnUnprojectedParentCamera(element);
    return child;
  }
  auto* wrapper = _document->makeNode<Layer>();
  // Same size as the box that declared the camera: children keep resolving percentages, centres and
  // two-edge constraints against the reference they were authored against.
  wrapper->width = referenceWidthPx;
  wrapper->height = referenceHeightPx;
  wrapper->percentWidth = NAN;
  wrapper->percentHeight = NAN;
  wrapper->includeInLayout = false;
  // The camera origin is relative to the border box. Its child keeps the CSS containing
  // block it had before the wrapper was inserted.
  if (!parent->padding.isZero()) wrapper->referencePadding = Padding{};
  wrapper->padding = child->referencePadding.value_or(parent->padding);
  wrapper->left = camera.localOrigin.x;
  wrapper->top = camera.localOrigin.y;
  wrapper->perspective = camera.distancePx;
  // Without a 3D context the runtime flattens the child before projecting, which drops the camera.
  wrapper->preserve3D = true;
  TranslateParentAnchors(child, camera.localOrigin);
  wrapper->children.push_back(child);
  return wrapper;
}

//==================================================================================================
// Body / element conversion
//==================================================================================================

Layer* HTMLParserContext::convertBody(const std::shared_ptr<DOMNode>& body, float canvasW,
                                      float canvasH) {
  HTMLInheritedStyle inherited = _styleCascade->resolveInheritedStyle(body, HTMLInheritedStyle{});
  HTMLBoxAttributes box = _styleCascade->computeBoxAttributes(body);

  auto layer = _document->makeNode<Layer>();
  layer->width = canvasW;
  layer->height = canvasH;
  layer->percentWidth = NAN;
  layer->percentHeight = NAN;

  bool hasBgVisuals = HTMLLayerBuilder::hasBackgroundVisuals(box);
  if (hasBgVisuals) {
    _layerBuilder->applyBackgroundVisuals(layer, box);
    if (!HTMLLayerBuilder::usesBackgroundLayout(box) && !box.backgroundImage.empty() &&
        ToLower(box.backgroundImage).find("url(") != std::string::npos) {
      applyBackgroundImageFill(box, layer);
    }
  }
  _layerBuilder->applyLayerAttributes(layer, body, box);

  // Hoist any `box-shadow` off the clipped layer so `overflow: hidden` does not also clip the
  // shadow. `wrapper` is `layer` when no split happens.
  Layer* wrapper = _layerBuilder->maybeSplitBoxShadowFromClip(layer);

  _layerBuilder->applyLayoutAttributes(layer, box);

  HTMLInheritedStyle childInherited = inherited;
  forwardParentCamera(box, childInherited);

  auto child = body->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Element) {
      auto* childLayer = convertElement(child, childInherited, 1);
      if (childLayer) {
        appendElementChild(layer, childLayer, child, box);
      }
    } else if (child->type == DOMNodeType::Text) {
      // Stray text directly under <body> — match convertContainer's behaviour so authors
      // who write `<body>hello</body>` get a visible result instead of silent loss.
      std::string trimmed = Trim(child->name);
      if (!trimmed.empty()) {
        warn("html: stray text inside <body>; emitted as anonymous text leaf");
        HTMLBoxAttributes leafBox = HTMLBoxAttributes{};
        auto anon = MakeStrayTextSpan(trimmed);
        Layer* leaf = convertTextLeaf(anon, leafBox, childInherited);
        if (leaf) {
          layer->children.push_back(leaf);
        }
      }
    }
    child = child->getNextSibling();
  }
  assignElementId(wrapper, body);
  return wrapper;
}

void HTMLParserContext::attachParentCamera(const std::shared_ptr<DOMNode>& element,
                                           const HTMLInheritedStyle& inherited) {
  const HTMLParentCamera& camera = inherited.parentCamera;
  if (!camera.Has()) {
    return;
  }
  if (!camera.HasOrigin()) {
    // The wrapper is placed at the parent's vanishing point, so a camera whose `perspective-origin`
    // never resolved cannot be wrapped and its projection is dropped. The cascade reports that
    // unresolvable origin; guessing one here would move the projection of the whole subtree.
    return;
  }
  // The camera is carried by a wrapper layer, never folded into a pose: PAGX composes a layer's
  // `perspective` outside its pose, so a fixed camera stays static while the pose interpolates.
  // Folding it per keyframe is what made `translateZ 0 -> 50` under `perspective: 100` settle at
  // 114px instead of the CSS 133px, and the wrapper is also the only way to carry a
  // `perspective-origin`, which PAGX projects about the layer origin.
  _pendingChildCamera[element.get()] = {camera, inherited.parentWidthPx, inherited.parentHeightPx};
}

void HTMLParserContext::warnUnprojectedParentCamera(const std::shared_ptr<DOMNode>& element) {
  if (_flowChildPerspectiveWarned) {
    return;
  }
  HTMLDiagnosticSink silentDiagnostics(false);
  HTMLValueParser silentParser(silentDiagnostics, _canvasWidth, _canvasHeight);
  const auto& style = _styleCascade->getResolvedStyle(element);
  const HTMLTransformReference reference = _styleCascade->getTransformReferenceSize(element);
  const bool animatesTransform =
      Animates3DTransform(_styleCascade->keyframes(), style, silentParser, reference);
  Matrix3D pose = {};
  const bool ownPoseOn3D =
      animatesTransform ||
      (ParseCssTransformList(LookupProperty(style, "transform"), silentParser, silentDiagnostics,
                             &pose, reference.widthPx, reference.heightPx) &&
       !IsFlatTransform(pose));
  // A `preserve-3d` layer with no pose of its own still forwards the parent camera to the 3D poses
  // below it in CSS. The wrapper cannot be inserted here, so that camera is lost for the whole
  // subtree and the child check alone would stay silent about it.
  const bool subtreeOn3D = !ownPoseOn3D &&
                           ToLower(LookupProperty(style, "transform-style")) == "preserve-3d" &&
                           SubtreePosesOffThePlane(element, _styleCascade.get(), silentParser);
  if (!ownPoseOn3D && !subtreeOn3D) {
    return;
  }
  if (subtreeOn3D) {
    _diagnostics->warn(
        "html: perspective on the parent of <" + element->name +
        "> cannot be projected through this preserve-3d layer: its layout position or camera "
        "matrix "
        "cannot be represented, so 3D poses in its subtree are not projected by the parent camera");
  } else {
    _diagnostics->warn(
        "html: perspective on the parent of <" + element->name +
        "> cannot be projected onto this child: its layout position or camera matrix cannot be "
        "represented, so its vanishing point is not applied");
  }
  _flowChildPerspectiveWarned = true;
}

void HTMLParserContext::forwardParentCamera(const HTMLBoxAttributes& box,
                                            HTMLInheritedStyle& childInherited) {
  childInherited.parentCamera.distancePx = box.camera.distancePx;
  const bool hasCamera = box.camera.distancePx > 0.0f && std::isfinite(box.camera.localOrigin.x) &&
                         std::isfinite(box.camera.localOrigin.y);
  childInherited.parentCamera.localOrigin.x = hasCamera ? box.camera.localOrigin.x : NAN;
  childInherited.parentCamera.localOrigin.y = hasCamera ? box.camera.localOrigin.y : NAN;
  childInherited.parentWidthPx = box.widthPx;
  childInherited.parentHeightPx = box.heightPx;
}

Layer* HTMLParserContext::convertElement(const std::shared_ptr<DOMNode>& element,
                                         const HTMLInheritedStyle& inherited, int depth) {
  if (depth >= MAX_HTML_RECURSION_DEPTH) {
    warn("html: maximum recursion depth reached; element skipped");
    return nullptr;
  }
  if (element->type != DOMNodeType::Element) {
    return nullptr;
  }
  const std::string& tag = element->name;

  // PAGX round-trip text groups (WOFF2/PUA export output). The host element carries the
  // original Text semantics in data-pagx-* attributes; part elements only repeat the
  // pre-shaped PUA characters and are skipped entirely so the glyphs never leak into the
  // restored document. Host detection wins when both markers are present, so an edited
  // element that still carries the semantics is never dropped.
  bool isPagxTextHost = element->findAttribute("data-pagx-text") != nullptr;
  if (!isPagxTextHost && element->findAttribute("data-pagx-text-part") != nullptr) {
    return nullptr;
  }
  if (isPagxTextHost && IsContainerTag(tag)) {
    // Per-glyph / TextModifier / TextPath container host: convert the whole container into a
    // single semantic Text layer instead of recursing into its PUA glyph spans.
    HTMLBoxAttributes box = _styleCascade->computeBoxAttributes(element);
    attachParentCamera(element, inherited);
    return _layerBuilder->wrapForMargin(
        _textFragmentBuilder->convertPAGXTextHost(element, inherited, box), box);
  }

  if (tag == "br") {
    auto layer = _document->makeNode<Layer>();
    auto text = _document->makeNode<Text>();
    text->text = "\n";
    text->fontFamily = inherited.primaryFontFamily.empty() ? HTML_DEFAULT_FONT_FAMILY
                                                           : inherited.primaryFontFamily;
    text->fontStyle = ResolveHTMLFontStyleName(inherited.fontStyleName);
    text->fauxBold = inherited.fauxBold;
    text->fauxItalic = inherited.fauxItalic;
    text->fontSize = HTML_DEFAULT_FONT_SIZE;
    layer->contents.push_back(text);
    return layer;
  }
  if (tag == "svg") {
    HTMLBoxAttributes box = _styleCascade->computeBoxAttributes(element);
    attachParentCamera(element, inherited);
    return _layerBuilder->wrapForMargin(convertInlineSvg(element, box, inherited), box);
  }
  if (tag == "img") {
    HTMLBoxAttributes box = _styleCascade->computeBoxAttributes(element);
    attachParentCamera(element, inherited);
    return _layerBuilder->wrapForMargin(convertImage(element, box), box);
  }

  HTMLInheritedStyle childInherited = _styleCascade->resolveInheritedStyle(
      element, inherited, /*recordFontFallbacks=*/!isPagxTextHost);
  HTMLBoxAttributes box = _styleCascade->computeBoxAttributes(element);
  attachParentCamera(element, inherited);

  if (IsContainerTag(tag)) {
    return _layerBuilder->wrapForMargin(convertContainer(element, box, childInherited, depth), box);
  }
  if (IsTextLeafTag(tag)) {
    // HTML allows mixed content: a <span> / <p> may contain inline-block children
    // (<div>, <svg>, <img>, ...). Strict text-leaf handling would drop them. When we
    // detect any non-inline-run element child, fall back to container handling so
    // both the text fragments and the block children survive as sibling layers.
    // A data-pagx-text host is exempt: its text semantics live in the attribute and its
    // DOM content is PUA glyph characters, so converting it as a container would leak the
    // glyphs as stray text. The host is restored by convertTextLeaf even when an editor
    // added block children to it.
    bool hasBlockChild = false;
    for (auto c = element->getFirstChild(); c; c = c->getNextSibling()) {
      if (c->type != DOMNodeType::Element) continue;
      if (IsInlineLeafChildName(c->name)) continue;
      hasBlockChild = true;
      break;
    }
    if (hasBlockChild && !isPagxTextHost) {
      return _layerBuilder->wrapForMargin(convertContainer(element, box, childInherited, depth),
                                          box);
    }
    if (hasBlockChild) {
      warn("html: block children inside a data-pagx-text host are ignored");
    }
    return _layerBuilder->wrapForMargin(convertTextLeaf(element, box, childInherited), box);
  }
  if (_options.preserveUnknownElements) {
    warn("html: unknown element '" + tag + "' preserved as placeholder");
    auto layer = _document->makeNode<Layer>();
    layer->customData["html-unknown"] = tag;
    return layer;
  }
  warn("html: element '" + tag + "' not supported; skipped");
  return nullptr;
}

Layer* HTMLParserContext::convertContainer(const std::shared_ptr<DOMNode>& element,
                                           const HTMLBoxAttributes& box,
                                           const HTMLInheritedStyle& inherited, int depth) {
  bool hasBgVisuals = HTMLLayerBuilder::hasBackgroundVisuals(box);

  auto layer = _document->makeNode<Layer>();
  _layerBuilder->applySizeAndPosition(layer, box);
  _layerBuilder->applyLayerAttributes(layer, element, box);

  if (hasBgVisuals) {
    _layerBuilder->applyBackgroundVisuals(layer, box);
    // A `url(...)` background is recovered as an ImagePattern fill here (it needs the image
    // registry + native-size decoding the layer builder has no access to). Runs right after the
    // background geometry is emitted so the fill stacks on top of it.
    if (!HTMLLayerBuilder::usesBackgroundLayout(box) && !box.backgroundImage.empty() &&
        ToLower(box.backgroundImage).find("url(") != std::string::npos) {
      applyBackgroundImageFill(box, layer);
    }
  }

  _layerBuilder->applyBoxTransform(layer, box, element->name);

  // Must run after applyBackgroundVisuals(): the fold reuses the rounded Rectangle just
  // emitted into `layer->contents` as the image's fill geometry.
  if (foldRoundedImageWrapper(element, box, layer)) {
    return layer;
  }

  // Hoist any non-inset `box-shadow` off the clipping layer so `overflow: hidden` does not
  // cut the shadow. `wrapper` is `layer` when no split happens; both children added below
  // and the layout-host machinery continue to operate on `layer` (now potentially the
  // inner of the split).
  Layer* wrapper = _layerBuilder->maybeSplitBoxShadowFromClip(layer);

  _layerBuilder->applyLayoutAttributes(layer, box);

  HTMLInheritedStyle childInherited = inherited;
  forwardParentCamera(box, childInherited);
  auto child = element->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Element) {
      auto* childLayer = convertElement(child, childInherited, depth + 1);
      if (childLayer) {
        appendElementChild(layer, childLayer, child, box);
      }
    } else if (child->type == DOMNodeType::Text) {
      std::string trimmed = Trim(child->name);
      if (!trimmed.empty()) {
        warn("html: stray text inside non-text container; emitted as anonymous text leaf");
        HTMLBoxAttributes leafBox = HTMLBoxAttributes{};
        auto anon = MakeStrayTextSpan(trimmed);
        Layer* leaf = convertTextLeaf(anon, leafBox, inherited);
        if (leaf) {
          layer->children.push_back(leaf);
        }
      }
    }
    child = child->getNextSibling();
  }
  // Rebuild any CSS mask / clip-path into a PAGX mask layer on the masked content layer. Runs
  // after children are attached so the mask layer is appended last; it shares `layer`'s local
  // coordinate origin (the mask SVG geometry is in the masked element's own 0..W/0..H space).
  applyMaskOrClip(layer, box);
  // Reshape the rectangular `overflow: hidden` clip into the border-radius outline so descendants
  // are rounded-clipped. Runs after `applyMaskOrClip` so its single-mask-slot check is accurate,
  // and is skipped for the folded single-image case (which returned early above).
  applyRoundedOverflowClip(layer, box);
  assignElementId(wrapper, element);
  return wrapper;
}

//==================================================================================================
// Text leaf conversion — thin forwarder to `_textFragmentBuilder`.
//==================================================================================================

Layer* HTMLParserContext::convertTextLeaf(const std::shared_ptr<DOMNode>& element,
                                          const HTMLBoxAttributes& box,
                                          const HTMLInheritedStyle& inherited) {
  auto* layer = _textFragmentBuilder->convertTextLeaf(element, box, inherited);
  // Text leaves bypass convertContainer(), so they must pass through the same registration hook
  // here. HTMLTextFragmentBuilder assigns authored ids/names to the layer, but a bare allocator
  // assignment does not enqueue CSS animations for the post-tree animation pass. Without this,
  // animations on <span>/<a>/<p>/<h1>... elements are silently dropped while identical styles on
  // a <div> work, which is especially visible for per-character text animations.
  assignElementId(layer, element);
  return layer;
}

}  // namespace pagx
