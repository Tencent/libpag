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

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/SVGImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/svg/SMILAnimationParser.h"
#include "pagx/svg/SVGCssRules.h"
#include "pagx/xml/XMLDOM.h"

namespace tgfx {
class Typeface;
}

namespace pagx {

class Font;

static constexpr int MAX_SVG_RECURSION_DEPTH = 128;

/**
 * Endpoint position and tangent angle for SVG marker placement.
 */
struct MarkerPoint {
  float x = 0;
  float y = 0;
  float angle = 0;  // Tangent angle in radians.
};

/**
 * Type of shadow-only filter for determining how to handle element content.
 */
enum class ShadowOnlyType {
  None,        // Not a shadow-only filter, render normally.
  DropShadow,  // Shadow-only DropShadow: needs fill content as shadow source.
  InnerShadow  // Shadow-only InnerShadow: no fill needed, uses layer alpha.
};

/**
 * Inherited SVG style properties that cascade down the element tree.
 */
struct InheritedStyle {
  std::string fill = {};              // Empty means not set, "none" means no fill.
  std::string stroke = {};            // Empty means not set.
  std::string fillOpacity = {};       // Empty means not set.
  std::string strokeOpacity = {};     // Empty means not set.
  std::string fillRule = {};          // Empty means not set.
  std::string strokeDasharray = {};   // Empty means not set, "none" means solid line.
  std::string strokeDashoffset = {};  // Empty means not set.
  std::string strokeWidth = {};       // Empty means not set.
  std::string strokeLinecap = {};     // Empty means not set.
  std::string strokeLinejoin = {};    // Empty means not set.
  std::string strokeMiterlimit = {};  // Empty means not set.
  std::string color = {};             // Empty means not set.
  std::string stopColor = {};         // Empty means not set.
  std::string stopOpacity = {};       // Empty means not set.
  // Text properties.
  std::string fontFamily = {};      // Empty means not set.
  std::string fontSize = {};        // Empty means not set.
  std::string fontWeight = {};      // Empty means not set.
  std::string fontStyle = {};       // Empty means not set (normal/italic/oblique).
  std::string letterSpacing = {};   // Empty means not set.
  std::string textAnchor = {};      // Empty means not set (start/middle/end).
  std::string textDecoration = {};  // Empty means not set (underline/line-through).
  std::string textTransform = {};   // Empty means not set (uppercase/lowercase/capitalize).
};

/**
 * Internal SVG parser implementation using expat-based XML DOM parsing.
 */
class SVGParserContext {
 public:
  explicit SVGParserContext(const SVGImporter::Options& options);

  std::shared_ptr<PAGXDocument> parse(const uint8_t* data, size_t length);
  std::shared_ptr<PAGXDocument> parseFile(const std::string& filePath);

 private:
  friend class SVGFilterParser;

  std::shared_ptr<PAGXDocument> parseDOM(const std::shared_ptr<XMLDOM>& dom);

  void parseDefs(const std::shared_ptr<DOMNode>& defsNode);

  bool isElementHidden(const std::shared_ptr<DOMNode>& element);
  bool isElementHiddenIncludingAncestors(const std::shared_ptr<DOMNode>& element);
  bool isUseTargetHidden(const std::shared_ptr<DOMNode>& element);

  Layer* convertToLayer(const std::shared_ptr<DOMNode>& element, const InheritedStyle& parentStyle,
                        int depth = 0);
  // Instantiates a <use> that references a container element (<symbol>/<g>/<svg>) as a group layer.
  // convertElement/convertUse only produce leaf shapes and return null for containers, which would
  // silently drop referenced sub-trees. Applies the use's x/y offset and, for <symbol>/<svg> with a
  // viewBox, the preserveAspectRatio viewport fit. Returns null if nothing renderable is produced.
  Layer* convertUseContainer(const std::shared_ptr<DOMNode>& useElement,
                             const std::shared_ptr<DOMNode>& refElement,
                             const InheritedStyle& inheritedStyle, int depth);
  void convertChildren(const std::shared_ptr<DOMNode>& element, std::vector<Element*>& contents,
                       const InheritedStyle& inheritedStyle,
                       ShadowOnlyType shadowOnlyType = ShadowOnlyType::None);
  std::shared_ptr<DOMNode> selectSwitchChild(const std::shared_ptr<DOMNode>& element);
  bool evaluateSwitchConditions(const std::shared_ptr<DOMNode>& element);
  Element* convertElement(const std::shared_ptr<DOMNode>& element);
  Element* convertRect(const std::shared_ptr<DOMNode>& element);
  Element* convertCircle(const std::shared_ptr<DOMNode>& element);
  Element* convertEllipse(const std::shared_ptr<DOMNode>& element);
  Element* convertLine(const std::shared_ptr<DOMNode>& element);
  Element* convertPolyline(const std::shared_ptr<DOMNode>& element);
  Element* convertPolygon(const std::shared_ptr<DOMNode>& element);
  Element* convertPath(const std::shared_ptr<DOMNode>& element);
  Group* convertText(const std::shared_ptr<DOMNode>& element, const InheritedStyle& inheritedStyle);
  // Decoded @font-face typeface keyed by normalized CSS family name.
  struct Woff2FontFace {
    std::shared_ptr<tgfx::Typeface> typeface = {};
  };
  // Scans the document's <style> text for @font-face WOFF2 data URIs and decodes them.
  void collectWoff2FontFaces(const std::shared_ptr<DOMNode>& root);
  // True when the <text> element or one of its direct <tspan> children lists a decoded family in
  // its CSS font-family fallback chain.
  bool hasWoff2TextFont(const std::shared_ptr<DOMNode>& element,
                        const InheritedStyle& inheritedStyle);
  // Returns the normalized key of the first family in a CSS font-family list that names a decoded
  // @font-face, or an empty string when none matches.
  std::string findWoff2FamilyKey(const std::string& fontFamilyList) const;
  // Rebuilds a <text> (single run or <tspan> runs) as one Text with pre-shaped GlyphRuns.
  // Returns nullptr when the element cannot be represented this way so the legacy path runs.
  Group* convertWoff2Text(const std::shared_ptr<DOMNode>& element,
                          const InheritedStyle& inheritedStyle);
  // Returns the PAGX Font resource for a decoded family, building its glyphs on first use.
  Font* getOrCreateWoff2Font(const std::string& familyKey);
  // One positioned line of text collected while walking a <text> element's children.
  struct TextLine {
    float startX = 0;
    float baseline = 0;
    std::string text = {};
    // Effective fill of the run; runs with different fills are emitted as separate text nodes
    // because a PAGX Text node carries a single paint. Opacity rides along: a PAGX Fill applies one
    // alpha to the whole run.
    std::string fill = {};
    float fillOpacity = 1.0f;
    int decoration = 0;     // Schema::TextDecoration value carried by the run.
    int textTransform = 0;  // Resolved CSS text-transform of the run.
  };
  // State shared across the recursive <text>/<tspan> walk in collectTextRuns.
  struct TextWalkState {
    std::vector<TextLine> lines = {};
    int currentLineIndex = -1;
    float currentX = 0;
    float currentY = 0;
    float fontSize = 12;
    // Combined raw content of every descendant text node, used when a <textPath> turns the
    // run into path-following text (per-line positioning does not apply there).
    std::string textContent = {};
    std::shared_ptr<DOMNode> textPathElement = nullptr;
  };
  // Recursively walks <text> children, nested <tspan> elements and inline wrappers such as <a>,
  // tracking explicit x/y (absolute) and dx/dy (relative) pen positioning, and splits content into
  // lines on baseline jumps larger than half the font size.
  void collectTextRuns(const std::shared_ptr<DOMNode>& element, TextWalkState* state,
                       const InheritedStyle& parentStyle, int depth = 0);
  void advanceTextPosition(const std::shared_ptr<DOMNode>& element, TextWalkState* state);
  TextPath* convertTextPath(const std::shared_ptr<DOMNode>& textPathElement,
                            const std::shared_ptr<DOMNode>& textElement);
  Element* convertUse(const std::shared_ptr<DOMNode>& element);
  Element* convertImage(const std::shared_ptr<DOMNode>& element);
  Group* buildImageGroup(const std::string& imageHref, float x, float y, float width, float height);

  LinearGradient* convertLinearGradient(const std::shared_ptr<DOMNode>& element,
                                        const Rect& shapeBounds);
  RadialGradient* convertRadialGradient(const std::shared_ptr<DOMNode>& element,
                                        const Rect& shapeBounds);
  // Resolves a gradient's local href / xlink:href to another linearGradient or radialGradient.
  std::shared_ptr<DOMNode> resolveGradientReference(const std::shared_ptr<DOMNode>& element);
  // Returns the first non-empty value of `name` found along the gradient's href chain.
  std::string getGradientAttribute(const std::shared_ptr<DOMNode>& element, const std::string& name,
                                   const std::string& defaultValue);
  // Appends stops from the first gradient in the href chain that declares direct <stop> children.
  void collectGradientStops(const std::shared_ptr<DOMNode>& element,
                            std::vector<ColorStop*>& colorStops);
  ImagePattern* convertPattern(const std::shared_ptr<DOMNode>& element, const Rect& shapeBounds);

  Layer* convertMaskElement(const std::shared_ptr<DOMNode>& maskElement,
                            const InheritedStyle& parentStyle);
  void parseMaskChildren(const std::shared_ptr<DOMNode>& parent, Layer* maskLayer,
                         const InheritedStyle& parentStyle, const Matrix& parentMatrix);
  // SVG clip-path samples only the filled area, which is what a contour mask expresses. Strokes
  // would widen that area and objectBoundingBox units are not rescaled by the importer, so both
  // keep the alpha mask form instead.
  MaskType clipPathMaskType(const std::shared_ptr<DOMNode>& clipElement);
  bool clipPathContentHasStroke(const std::shared_ptr<DOMNode>& element, bool inheritedStroke);
  // Converts SVG filter element to PAGX filters/styles.
  // Returns true if the filter was successfully converted, false otherwise.
  // If outShadowOnlyType is provided, it will be set to indicate the type of shadow-only filter
  // (DropShadow or InnerShadow) if all converted filters are shadow-only.
  bool convertFilterElement(const std::shared_ptr<DOMNode>& filterElement,
                            std::vector<LayerFilter*>& filters, std::vector<LayerStyle*>& styles,
                            ShadowOnlyType* outShadowOnlyType = nullptr);

  void addFillStroke(const std::shared_ptr<DOMNode>& element, std::vector<Element*>& contents,
                     const InheritedStyle& inheritedStyle, bool includeFill = true);

  Rect getShapeBounds(const std::shared_ptr<DOMNode>& element);

  // Returns the total geometric length of the element's outline by building its tgfx::Path and
  // summing every contour via PathMeasure. Used to honour the SVG `pathLength` attribute when
  // scaling `stroke-dasharray` / `stroke-dashoffset`. Returns 0 for unsupported or empty shapes.
  float computePathTotalLength(const std::shared_ptr<DOMNode>& element);

  InheritedStyle computeInheritedStyle(const std::shared_ptr<DOMNode>& element,
                                       const InheritedStyle& parentStyle);
  InheritedStyle computeInheritedStyleFromRoot(const std::shared_ptr<DOMNode>& element);

  Color parseColor(const std::string& value);
  Color parseColorWithStyle(const std::string& value, const InheritedStyle& inheritedStyle);
  float parseLength(const std::string& value, float containerSize);
  void parseGradientStops(const std::shared_ptr<DOMNode>& element,
                          std::vector<ColorStop*>& colorStops);
  // Like parseLength, but uses the given fontSize for em/rem unit conversion instead of the
  // default 16px. Returns 0 if value is empty.
  float parseLengthEm(const std::string& value, float containerSize, float fontSize);
  // Parses one explicit SVG dimension attribute into `result`. Percentages resolve against
  // `containerSize`; absent, auto, malformed, non-finite or negative values return false.
  bool parseExplicitDimension(const std::string& value, float containerSize, float* result);
  // Parses explicit width/height on a nested <svg> into the layer's authored dimensions.
  void parseNestedSvgDimensions(const std::shared_ptr<DOMNode>& element, Layer* layer);
  std::vector<float> parseViewBox(const std::string& value);
  PathData parsePoints(const std::string& value, bool closed);
  std::string resolveUrl(const std::string& url);

  // Helpers for parsing filter primitive attributes.
  std::pair<float, float> parseFilterOffset(const std::shared_ptr<DOMNode>& node);
  std::pair<float, float> parseFilterBlur(const std::shared_ptr<DOMNode>& node);
  Color parseFilterColorMatrix(const std::shared_ptr<DOMNode>& node);

  // Create a DropShadowFilter node with the given parameters.
  DropShadowFilter* createDropShadow(float offsetX, float offsetY, float blurX, float blurY,
                                     const Color& color, bool shadowOnly);

  // Helper to get attribute from DOMNode.
  std::string getAttribute(const std::shared_ptr<DOMNode>& node, const std::string& name,
                           const std::string& defaultValue = "");

  // Parse style properties (from CSS style rules and the inline style attribute) for a node.
  // Returns a cached reference to avoid redundant parsing for the same node.
  const std::unordered_map<std::string, std::string>& getStyleProperties(
      const std::shared_ptr<DOMNode>& node);

  // Get href attribute from DOMNode, checking both "href" and "xlink:href".
  std::string getHrefAttribute(const std::shared_ptr<DOMNode>& node);

  // Register an image resource and return its node pointer.
  // If the image source (data URI or path) has already been registered, returns the existing node.
  Image* registerImageResource(const std::string& imageSource);

  // Register a PathData resource and return its reference ID (e.g., "@path0").
  // This creates a new PathData resource in the document's resources list.
  std::string registerPathDataResource(PathData* pathData);

  // Expand SVG marker references (marker-start/marker-mid/marker-end) into PAGX layers.
  // Returns marker layers to be added as siblings of the shape layer.
  std::vector<Layer*> expandMarkers(const std::shared_ptr<DOMNode>& element,
                                    const InheritedStyle& inheritedStyle);

  // Create a single marker layer at the given position and angle.
  Layer* createMarkerLayer(const std::string& markerId, const MarkerPoint& point, float strokeWidth,
                           const InheritedStyle& inheritedStyle);

  // Merge adjacent layers that have the same shape geometry.
  // This optimizes the output by combining Fill and Stroke for identical shapes into one Layer.
  void mergeAdjacentLayers(std::vector<Layer*>& layers);

  // Collect all IDs from the SVG document to avoid conflicts when generating new IDs.
  void collectAllIds(const std::shared_ptr<DOMNode>& node);

  // First pass: count references to gradients/patterns in defs.
  void countColorSourceReferences(const std::shared_ptr<DOMNode>& root);
  void countColorSourceReferencesInElement(const std::shared_ptr<DOMNode>& element);

  // Generate a unique ID that doesn't conflict with existing SVG IDs.
  std::string generateUniqueId(const std::string& prefix);

  // Count url() references in fill/stroke attributes for gradient/pattern deduplication.
  void countUrlReference(const std::string& attrValue);

  // Generate a unique ColorSource ID for resources.
  std::string generateColorSourceId();

  // Parse data-* attributes from element and add to node's customData.
  void parseCustomData(const std::shared_ptr<DOMNode>& element, Node* node);

  // Recursively collect SMIL animation elements (animate/animateTransform/animateMotion/set)
  // grouped by their parent SVG graphics element. Populates _smilAnimations.
  void collectSMILAnimations(const std::shared_ptr<DOMNode>& node);

  // Ensure the given element has an id (generating one if missing) and record the mapping from
  // DOM element to AnimatedNodeInfo so buildAnimation can later resolve targets. Transform
  // animations are baked onto the Layer matrix channel, so no Group child is created. Returns the
  // resolved target id (empty when element has no SMIL animations and nothing is recorded).
  std::string registerAnimatedElement(const std::shared_ptr<DOMNode>& element, Layer* layer);

  // Build the top-level Animation node from _smilAnimations + _animatedNodeMap, append it to
  // doc->animations, and attach an AnimationTimeline to the root layer. No-op when no SMIL
  // animations were collected.
  void buildAnimation(Layer* rootLayer);

  // Registers a PAGX filter node created by convertFilterElement so it can be targeted by SMIL
  // animations on the fe* primitives that produced it. Assigns an id, registers the filter in the
  // document's nodeMap, and records the contributing fe* DOM elements in _feToFilterMap so
  // registerAnimatedElement can later resolve their <animate> children to this filter node. Each
  // source may be null when the filter was created without that primitive. TextureFilter is the
  // exception: its animations are rejected, so only the primitive mappings are recorded to surface
  // diagnostics without leaving an unreferenced filter id in the document.
  void registerFilterAnimationTarget(LayerFilter* filterNode,
                                     const std::shared_ptr<DOMNode>& primaryElement,
                                     const std::shared_ptr<DOMNode>& secondaryElement);

  // Records one fe* primitive → filter mapping and, when the primitive carries SMIL animation
  // children, the AnimatedNodeInfo buildAnimation needs to emit its channels.
  void registerFeAnimationTarget(const std::shared_ptr<DOMNode>& feElement,
                                 LayerFilter* filterNode);

  // Whether the given SVG element has collected SMIL animation children.
  bool hasSmilAnimation(const std::shared_ptr<DOMNode>& element) const;

  // The SMIL parser reads the same attribute/style helpers this context exposes to the importer.
  // Both live in src/pagx/svg, so the friendship stays inside the import implementation instead of
  // reaching into the public headers.
  friend class SMILAnimationParser;

  // Get or create ColorSource for a gradient/pattern reference.
  // If the reference is used multiple times, the ColorSource is added to resources.
  // Returns the ColorSource (either new inline instance or reference to resource).
  ColorSource* getColorSourceForRef(const std::string& refId, const Rect& shapeBounds);

  SVGImporter::Options _options = {};
  std::shared_ptr<PAGXDocument> _document = nullptr;
  // Paint servers and effect definitions addressable through url(#id). Keep this narrower than
  // the general id index below so a malformed fill="url(#ordinary-shape)" does not accidentally
  // start behaving like a paint server.
  std::unordered_map<std::string, std::shared_ptr<DOMNode>> _defs = {};
  // Every id-bearing SVG element is addressable by href from <use> / <textPath>, regardless of
  // whether it lives in a root-level <defs>, a nested <defs>, or the rendered subtree.
  std::unordered_map<std::string, std::shared_ptr<DOMNode>> _elementsById = {};
  std::vector<Layer*> _maskLayers = {};
  // Instance counter for mask layers expanded from <use>; kept per parse so ids stay reproducible
  // across runs and do not race when several documents parse concurrently.
  int _maskInstanceSeq = 0;
  std::unordered_map<std::string, Image*> _imageSourceToId =
      {};                                             // Maps image source to resource node.
  // Decoded WOFF2 faces keyed by normalized font-family; PAGX Fonts are built lazily per family.
  std::unordered_map<std::string, Woff2FontFace> _woff2FontFaces = {};
  std::unordered_map<std::string, Font*> _woff2PAGXFonts = {};
  std::unordered_set<std::string> _woff2FailedFamilies = {};
  std::unordered_set<std::string> _existingIds = {};  // All IDs found in SVG to avoid conflicts.
  std::unordered_set<std::string> _useStack =
      {};  // Tracks <use> references being resolved to detect cycles.

  // ColorSource reference counting for gradients and patterns.
  // Key is the SVG def id (e.g., "gradient1"), value is the number of times it's referenced.
  std::unordered_map<std::string, int> _colorSourceRefCount = {};
  // Store the converted ColorSource by SVG def id (for reuse when refCount > 1).
  std::unordered_map<std::string, ColorSource*> _colorSourceCache = {};

  int _nextGeneratedId = 0;
  float _viewBoxWidth = 0;
  float _viewBoxHeight = 0;
  // viewBox -> document mapping. When it is pre-multiplied onto a single top-level layer, matrix
  // animations on that layer must compose with it instead of replacing the whole pose.
  Matrix _contentMatrix = Matrix::Identity();
  bool _contentMatrixBakedIntoLayer = false;
  const Layer* _contentMatrixLayer = nullptr;

 public:
  /** Returns the document viewBox width used for unit conversions (parseLength). */
  float getViewBoxWidth() const {
    return _viewBoxWidth;
  }
  /** Returns the document viewBox height used for unit conversions (parseLength). */
  float getViewBoxHeight() const {
    return _viewBoxHeight;
  }
  /** Returns the paint server or effect definition registered under `id`, or null. */
  std::shared_ptr<DOMNode> findDefinition(const std::string& id) const {
    auto it = _defs.find(id);
    return it == _defs.end() ? nullptr : it->second;
  }

  /** Returns the viewBox mapping pre-multiplied onto a single top-level layer. */
  const Matrix& getContentMatrix() const {
    return _contentMatrix;
  }
  /** Whether the viewBox mapping was baked into the animated top-level layer itself. */
  bool isContentMatrixBakedIntoLayer() const {
    return _contentMatrixBakedIntoLayer;
  }
  /**
   * The layer that actually received the baked viewBox mapping, or null when it was not baked.
   * Animations targeting a different layer (a hoisted pivot child, for example) must not apply the
   * mapping again: the parent already does, so multiplying twice squares the scale and offset.
   */
  const Layer* contentMatrixLayer() const {
    return _contentMatrixLayer;
  }

 private:
  // CSS style rules collected from every <style> element in the document.
  std::vector<SvgCssRule> _cssStyleRules = {};

  // Cache of parsed style properties per DOMNode to avoid redundant CSS parsing.
  std::unordered_map<const DOMNode*, std::unordered_map<std::string, std::string>>
      _stylePropertiesCache = {};

  // SMIL animation elements grouped by their parent SVG graphics element (raw DOMNode pointer
  // key, valid for the lifetime of the parsed XMLDOM which outlives parseDOM).
  std::unordered_map<const DOMNode*, SMILAnimationGroup> _smilAnimations = {};

  // Layers whose rotate-about-point animation was hoisted onto a parent pivot layer. Their matrix
  // keyframes are rewritten to pure rotation (no pivot compensation) during buildAnimation.
  std::unordered_map<const Layer*, std::pair<float, float>> _pivotNormalizedLayers = {};

  // PAGX node info for each animated SVG element, populated during convertToLayer and consumed
  // by buildAnimation. Key matches _smilAnimations so the two maps can be walked together.
  // One entry per converted instance: a <use> reference converts the same DOM subtree again, and
  // every instance carries its own AnimationObject.
  std::unordered_map<const DOMNode*, std::vector<AnimatedNodeInfo>> _animatedNodeMap = {};

  // Mapping from feGaussianBlur/feOffset DOM elements to the PAGX filter node they contributed
  // to (a single DropShadowFilter is built from multiple fe* primitives, so multiple DOM keys
  // may map to the same filter). Populated by registerFilterAnimationTarget, consumed by
  // registerAnimatedElement to route <animate> children of fe* elements to the filter node.
  std::unordered_map<const DOMNode*, LayerFilter*> _feToFilterMap = {};
};

}  // namespace pagx
