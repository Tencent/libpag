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

#include "pagx/SVGImporter.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include "pagx/DocumentAccess.h"
#include "pagx/PAGXDocument.h"
#include "pagx/SystemFonts.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGCssRules.h"
#include "pagx/svg/SVGFilterParser.h"
#include "pagx/svg/SVGParserContext.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTransformParser.h"
#include "pagx/types/TextBaseline.h"
#include "pagx/utils/CSSFontStyle.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ResourcePath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/PathMeasure.h"
#include "tgfx/core/Stroke.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

static constexpr float DEFAULT_FONT_SIZE = 16.0f;

template <typename T>
class SVGValueScope {
 public:
  explicit SVGValueScope(T& value) : value(value), saved(value) {
  }
  ~SVGValueScope() {
    value = saved;
  }

 private:
  T& value;
  T saved;
};

static Matrix ComputeViewBoxMatrix(const std::vector<float>& viewBox, float vpW, float vpH,
                                   const std::string& preserveAspectRatio);

std::shared_ptr<PAGXDocument> SVGImporter::Parse(const std::string& filePath,
                                                 const Options& options) {
  SVGParserContext parser(options);
  auto doc = parser.parseFile(filePath);
  if (doc) {
    // Convert relative paths to absolute paths
    std::string basePath = {};
    auto lastSlash = filePath.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
      basePath = filePath.substr(0, lastSlash + 1);
    }
    if (!basePath.empty()) {
      for (auto& node : doc->nodes) {
        if (node->nodeType() == NodeType::Image) {
          auto* image = static_cast<Image*>(node.get());
          if (IsRelativeFilePath(image->filePath)) {
            image->filePath = basePath + image->filePath;
          }
        }
      }
    }
  }
  return doc;
}

std::shared_ptr<PAGXDocument> SVGImporter::Parse(const uint8_t* data, size_t length,
                                                 const Options& options) {
  SVGParserContext parser(options);
  return parser.parse(data, length);
}

std::shared_ptr<PAGXDocument> SVGImporter::ParseString(const std::string& svgContent,
                                                       const Options& options) {
  return Parse(reinterpret_cast<const uint8_t*>(svgContent.data()), svgContent.size(), options);
}
// ============== SVGParserContext ==============

SVGParserContext::SVGParserContext(const SVGImporter::Options& options) : _options(options) {
}

std::shared_ptr<PAGXDocument> SVGParserContext::parse(const uint8_t* data, size_t length) {
  if (!data || length == 0) {
    return nullptr;
  }

  auto dom = XMLDOM::Make(data, length);
  if (!dom) {
    return nullptr;
  }

  return parseDOM(dom);
}

std::shared_ptr<PAGXDocument> SVGParserContext::parseFile(const std::string& filePath) {
  auto dom = XMLDOM::MakeFromFile(filePath);
  if (!dom) {
    return nullptr;
  }

  return parseDOM(dom);
}

std::shared_ptr<PAGXDocument> SVGParserContext::parseDOM(const std::shared_ptr<XMLDOM>& dom) {
  auto root = dom->getRootNode();
  if (!root || root->name != "svg") {
    return nullptr;
  }

  // Resolve the SVG viewport before fitting the resulting image into a PAGX target.
  // HTML supplies its CSS concrete object size as the viewport itself.
  auto viewBox = parseViewBox(getAttribute(root, "viewBox"));
  bool hasViewBox = viewBox.size() >= 4;
  bool hasTarget = std::isfinite(_options.targetWidth) && std::isfinite(_options.targetHeight);
  if ((hasViewBox && (viewBox[2] <= 0 || viewBox[3] <= 0)) ||
      (hasTarget && (_options.targetWidth <= 0 || _options.targetHeight <= 0))) {
    return PAGXDocument::Make(0, 0);
  }
  auto width = getAttribute(root, "width");
  auto height = getAttribute(root, "height");
  bool hasWidth = !width.empty() && width != "auto";
  bool hasHeight = !height.empty() && height != "auto";
  float referenceW = hasTarget ? _options.targetWidth : (hasViewBox ? viewBox[2] : 0);
  float referenceH = hasTarget ? _options.targetHeight : (hasViewBox ? viewBox[3] : 0);
  float viewportW = hasWidth ? parseLength(width, referenceW) : referenceW;
  float viewportH = hasHeight ? parseLength(height, referenceH) : referenceH;
  if (hasTarget && _options.useTargetAsViewport) {
    // CSS supplies the concrete viewport. A viewBox-less, explicitly zero-sized source
    // remains empty (for example a hidden SVG containing shared definitions).
    if (!hasViewBox && (viewportW <= 0 || viewportH <= 0)) {
      return PAGXDocument::Make(0, 0);
    }
    viewportW = _options.targetWidth;
    viewportH = _options.targetHeight;
  } else if (hasViewBox) {
    // A viewBox supplies an aspect ratio when one or both authored dimensions are absent.
    if (!hasWidth && !hasHeight) {
      viewportW = viewBox[2];
      viewportH = viewBox[3];
    } else if (!hasWidth) {
      viewportW = viewportH * viewBox[2] / viewBox[3];
    } else if (!hasHeight) {
      viewportH = viewportW * viewBox[3] / viewBox[2];
    }
  }
  if (viewportW <= 0 || viewportH <= 0) {
    return PAGXDocument::Make(0, 0);
  }
  _viewBoxWidth = hasViewBox ? viewBox[2] : viewportW;
  _viewBoxHeight = hasViewBox ? viewBox[3] : viewportH;
  float targetW = hasTarget ? _options.targetWidth : viewportW;
  float targetH = hasTarget ? _options.targetHeight : viewportH;
  _document = PAGXDocument::Make(targetW, targetH);
  parseCustomData(root, _document.get());

  // Collect all IDs from the SVG to avoid conflicts when generating new IDs.
  collectAllIds(root);

  // First pass: collect defs.
  auto child = root->getFirstChild();
  while (child) {
    if (child->name == "defs") {
      parseDefs(child);
    }
    child = child->getNextSibling();
  }

  // Parse <style> elements (can be in defs or directly under svg).
  CollectSvgClassRules(root, &_cssClassRules);

  // Second pass: count references to gradients/patterns.
  // This determines which ColorSources should be extracted to resources.
  countColorSourceReferences(root);

  // Collect SMIL animation elements grouped by their parent graphics element. Must run before
  // convertToLayer so the converter knows which elements have animations and can assign ids /
  // create Groups accordingly.
  collectSMILAnimations(root);

  // preserveAspectRatio maps SVG user space into its own viewport. The outer fit
  // maps the complete viewport into the PAGX layer, including any alignment offset.
  Matrix contentMatrix = Matrix::Identity();
  if (hasViewBox) {
    contentMatrix = ComputeViewBoxMatrix(viewBox, viewportW, viewportH,
                                         getAttribute(root, "preserveAspectRatio"));
  }
  if (targetW != viewportW || targetH != viewportH) {
    auto fit = ComputeViewBoxMatrix({0, 0, viewportW, viewportH}, targetW, targetH, "");
    contentMatrix = fit * contentMatrix;
  }
  bool needsContentTransform = !contentMatrix.isIdentity();

  // Compute initial inherited style from the root <svg> element.
  InheritedStyle rootStyle = {};
  rootStyle = computeInheritedStyle(root, rootStyle);

  // Collect converted layers.
  std::vector<Layer*> convertedLayers;
  child = root->getFirstChild();
  while (child) {
    if (child->name != "defs") {
      auto layer = convertToLayer(child, rootStyle);
      if (layer) {
        convertedLayers.push_back(layer);
      }
    }
    child = child->getNextSibling();
  }

  // Merge adjacent layers with the same geometry (optimize Fill + Stroke into one Layer).
  mergeAdjacentLayers(convertedLayers);

  // Apply content transform if needed. The viewBox -> target mapping must affect both the
  // converted layer's own contents AND any child layers (e.g. nested <g>) it owns. When there
  // is exactly one converted layer, pre-multiply the transform onto that layer's matrix so the
  // mapping covers the whole subtree without introducing an extra wrapper. Otherwise wrap all
  // layers in a fresh root layer that carries the transform.
  if (needsContentTransform) {
    if (convertedLayers.size() == 1) {
      auto* singleLayer = convertedLayers[0];
      singleLayer->matrix = contentMatrix * singleLayer->matrix;
      _contentMatrix = contentMatrix;
      _contentMatrixBakedIntoLayer = true;
      _contentMatrixLayer = singleLayer;
      _document->layers.push_back(singleLayer);
    } else {
      auto rootLayer = _document->makeNode<Layer>();
      rootLayer->matrix = contentMatrix;
      for (auto& layer : convertedLayers) {
        rootLayer->children.push_back(layer);
      }
      _document->layers.push_back(rootLayer);
    }
  } else {
    for (auto& layer : convertedLayers) {
      _document->layers.push_back(layer);
    }
  }

  // Build the SMIL Animation node (if any) and attach an AnimationTimeline to a root layer.
  // When the document has multiple top-level layers, wrap them in a new root layer to host the
  // timeline; single-layer documents reuse that layer directly.
  if (!_smilAnimations.empty()) {
    Layer* animationRootLayer = nullptr;
    if (_document->layers.size() == 1) {
      animationRootLayer = _document->layers[0];
    } else if (_document->layers.size() > 1) {
      animationRootLayer = _document->makeNode<Layer>();
      animationRootLayer->children = std::move(_document->layers);
      _document->layers.clear();
      _document->layers.push_back(animationRootLayer);
    }
    buildAnimation(animationRootLayer);
  }

  return _document;
}
void SVGParserContext::parseDefs(const std::shared_ptr<DOMNode>& defsNode) {
  auto child = defsNode->getFirstChild();
  while (child) {
    std::string id = getAttribute(child, "id");
    if (!id.empty()) {
      _defs[id] = child;
    }
    // Also handle nested defs.
    if (child->name == "defs") {
      parseDefs(child);
    }
    child = child->getNextSibling();
  }
}
// Splits "angle cx cy" style transform parameters into numbers.
static std::vector<float> ParseTransformParams(const std::string& value) {
  std::vector<float> params = {};
  std::string token = {};
  for (char ch : value) {
    if (ch == ',' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      if (!token.empty()) {
        params.push_back(strtof(token.c_str(), nullptr));
        token.clear();
      }
      continue;
    }
    token.push_back(ch);
  }
  if (!token.empty()) {
    params.push_back(strtof(token.c_str(), nullptr));
  }
  return params;
}

Layer* SVGParserContext::convertToLayer(const std::shared_ptr<DOMNode>& element,
                                        const InheritedStyle& parentStyle, int depth) {
  if (depth >= MAX_SVG_RECURSION_DEPTH) {
    return nullptr;
  }
  const auto& tag = element->name;

  if (tag == "defs" || tag == "linearGradient" || tag == "radialGradient" || tag == "pattern" ||
      tag == "mask" || tag == "clipPath" || tag == "filter" || tag == "marker" || tag == "style" ||
      tag == "title" || tag == "desc" || tag == "metadata" || tag == "symbol" || tag == "animate" ||
      tag == "animateTransform" || tag == "animateMotion" || tag == "set" || tag == "mpath") {
    return nullptr;
  }

  // Skip invisible elements (display:none or visibility:hidden).
  // Mask layers are handled separately via convertMaskElement.
  std::string display = getAttribute(element, "display");
  if (display == "none") {
    return nullptr;
  }
  std::string visibility = getAttribute(element, "visibility");
  if (visibility == "hidden") {
    return nullptr;
  }

  // Compute inherited style for this element.
  InheritedStyle inheritedStyle = computeInheritedStyle(element, parentStyle);

  auto layer = _document->makeNode<Layer>();

  // Parse common layer attributes.
  layer->id = getAttribute(element, "id");
  if ((!_effectStack.empty() || !_useStack.empty()) && !layer->id.empty()) {
    layer->id = generateUniqueId(layer->id + "_");
  }

  // Parse data-* custom attributes.
  parseCustomData(element, layer);

  std::string transform = getAttribute(element, "transform");
  if (!transform.empty()) {
    layer->matrix = MatrixFromSVGTransform(transform);
  }
  SVGValueScope<Matrix> contextScope(_contextPaintTransform);
  _contextPaintTransform = _contextPaintTransform * layer->matrix;

  std::string opacity = getAttribute(element, "opacity");
  if (!opacity.empty() && !_convertingClipPath) {
    layer->alpha = strtof(opacity.c_str(), nullptr);
  }

  std::string mixBlendMode = getAttribute(element, "mix-blend-mode");
  if (!mixBlendMode.empty()) {
    layer->blendMode = SVGBlendModeFromString(mixBlendMode);
  }

  // Handle filter attribute.
  std::string filterAttr = getAttribute(element, "filter");
  ShadowOnlyType shadowOnlyType = ShadowOnlyType::None;
  if (!_convertingClipPath && !filterAttr.empty() && filterAttr != "none") {
    std::string filterId = resolveUrl(filterAttr);
    auto filterIt = _defs.find(filterId);
    if (filterIt != _defs.end()) {
      bool filterConverted =
          convertFilterElement(filterIt->second, layer->filters, layer->styles, &shadowOnlyType);
      if (!filterConverted) {
        // Filter could not be fully converted to PAGX format.
        if (shadowOnlyType != ShadowOnlyType::None) {
          // For shadowOnly filters (e.g., inner shadow), the element exists solely to produce
          // the filter effect. If the filter cannot be converted, skip the entire element
          // to avoid rendering incorrect results (e.g., black fill instead of shadow effect).
          return nullptr;
        }
        // For non-shadowOnly filters, continue rendering the element without the filter effect.
        layer->filters.clear();
        layer->styles.clear();
      }
    }
  }

  // Convert contents.
  if (tag == "svg") {
    float width = parseLength(getAttribute(element, "width", "100%"), _viewBoxWidth);
    float height = parseLength(getAttribute(element, "height", "100%"), _viewBoxHeight);
    auto origin = Matrix::Translate(parseLength(getAttribute(element, "x"), _viewBoxWidth),
                                    parseLength(getAttribute(element, "y"), _viewBoxHeight));
    SVGValueScope<Matrix> viewportContextScope(_contextPaintTransform);
    _contextPaintTransform = _contextPaintTransform * origin;
    auto viewport = convertViewport(element, inheritedStyle, width, height, depth);
    if (viewport == nullptr) return nullptr;
    viewport->matrix = origin;
    layer->children.push_back(viewport);
  } else if (tag == "g") {
    if (!populateGroup(layer, element, inheritedStyle, depth)) {
      return nullptr;
    }
    if (auto* pivot = wrapGroupPivot(layer, element, depth)) {
      return pivot;
    }
  } else if (tag == "use") {
    populateUseLayer(layer, element, inheritedStyle, shadowOnlyType, depth);
  } else {
    populateShapeLayer(layer, element, inheritedStyle, shadowOnlyType, depth);
  }

  auto* contentLayer = layer;
  layer = wrapMarkers(layer, element, inheritedStyle);
  layer = applyMaskReferences(layer, element, depth);
  registerAnimatedElement(element, layer, contentLayer);
  return layer;
}

bool SVGParserContext::populateGroup(Layer* layer, const std::shared_ptr<DOMNode>& element,
                                     const InheritedStyle& inheritedStyle, int depth) {
  // Group: convert children as child layers.
  auto child = element->getFirstChild();
  while (child) {
    auto childLayer = convertToLayer(child, inheritedStyle, depth + 1);
    if (childLayer) {
      layer->children.push_back(childLayer);
    }
    child = child->getNextSibling();
  }
  // Skip empty <g> elements that have no renderable content and no visual effects.
  return !layer->children.empty() || !layer->contents.empty() || layer->mask != nullptr ||
         !layer->filters.empty() || !layer->styles.empty();
}

Layer* SVGParserContext::wrapGroupPivot(Layer* layer, const std::shared_ptr<DOMNode>& element,
                                        int depth) {
  // A rotate animation about a point ("angle cx cy") becomes a matrix with the pivot baked into
  // tx/ty. Consumers that decompose the matrix see a translation track, so hoist the pivot onto
  // a parent layer and let the animated layer rotate about its own origin instead.
  if (!layer->matrix.isIdentity() || !layer->contents.empty() || layer->children.empty()) {
    return nullptr;
  }
  auto smilIt = _smilAnimations.find(element.get());
  if (smilIt == _smilAnimations.end()) {
    return nullptr;
  }
  float pivotX = 0.0f;
  float pivotY = 0.0f;
  for (const auto& transformElement : smilIt->second.animateTransforms) {
    if (getAttribute(transformElement, "type") != "rotate") {
      continue;
    }
    auto valuesAttribute = getAttribute(transformElement, "values");
    std::string first = valuesAttribute.empty()
                            ? getAttribute(transformElement, "from")
                            : valuesAttribute.substr(0, valuesAttribute.find(';'));
    auto params = ParseTransformParams(first);
    if (params.size() >= 3) {
      pivotX = params[1];
      pivotY = params[2];
    }
    break;
  }
  if (pivotX == 0.0f && pivotY == 0.0f) {
    return nullptr;
  }
  // Registration normally happens after the content branch; the early return below skips
  // it, so the animated layer must be registered here.
  layer = applyMaskReferences(layer, element, depth);
  registerAnimatedElement(element, layer);
  // The compensation has to sit on a wrapper instead of the child's own matrix: a child
  // with a replace transform animation overwrites its matrix channel, which would drop the
  // T(-pivot) and shift the child to the pivot's origin.
  auto* compensation = _document->makeNode<Layer>();
  compensation->matrix = Matrix::Translate(-pivotX, -pivotY);
  compensation->children = std::move(layer->children);
  layer->children = {compensation};
  auto* pivotLayer = _document->makeNode<Layer>();
  pivotLayer->matrix = Matrix::Translate(pivotX, pivotY);
  pivotLayer->children.push_back(layer);
  layer->matrix = Matrix::Identity();
  _pivotNormalizedLayers[layer] = {pivotX, pivotY};
  return pivotLayer;
}

void SVGParserContext::populateUseLayer(Layer* layer, const std::shared_ptr<DOMNode>& element,
                                        const InheritedStyle& inheritedStyle,
                                        ShadowOnlyType shadowOnlyType, int depth) {
  // Instantiate the complete referenced element so its own styles, effects and paint servers
  // survive. Symbols and SVG roots additionally establish the use's viewport.
  std::string refId = resolveUrl(getHrefAttribute(element));
  auto refIt = refId.empty() ? _elementsById.end() : _elementsById.find(refId);
  bool handledAsContainer = false;
  if (_options.expandUseReferences && refIt != _elementsById.end() && _useStack.count(refId) == 0) {
    if (refIt->second->name == "symbol" || refIt->second->name == "svg") {
      auto* useGroup = convertUseViewport(element, refIt->second, inheritedStyle, depth);
      if (useGroup) layer->children.push_back(useGroup);
    } else {
      _useStack.insert(refId);
      auto offset = _document->makeNode<Layer>();
      offset->matrix = Matrix::Translate(parseLength(getAttribute(element, "x"), _viewBoxWidth),
                                         parseLength(getAttribute(element, "y"), _viewBoxHeight));
      SVGValueScope<Matrix> useContextScope(_contextPaintTransform);
      _contextPaintTransform = _contextPaintTransform * offset->matrix;
      auto referenced = convertToLayer(refIt->second, inheritedStyle, depth + 1);
      if (referenced) {
        offset->children.push_back(referenced);
        layer->children.push_back(offset);
      }
      _useStack.erase(refId);
    }
    handledAsContainer = true;
  }
  if (!handledAsContainer) {
    convertChildren(element, layer->contents, inheritedStyle, shadowOnlyType);
    // A <use> referencing a shape converts that shape's content into this layer, so the
    // referenced element's SMIL animations belong to this instance as well. Registering them on
    // the <use> element itself would find nothing: the animations live on the referenced node.
    if (refIt != _elementsById.end() && refIt->second != element) {
      registerAnimatedElement(refIt->second, layer);
    }
  }
}

void SVGParserContext::populateShapeLayer(Layer* layer, const std::shared_ptr<DOMNode>& element,
                                          const InheritedStyle& inheritedStyle,
                                          ShadowOnlyType shadowOnlyType, int depth) {
  const auto& tag = element->name;
  // Shape element: convert to vector contents.
  // Pass the shadow-only type to determine how to handle fill.
  auto fillPattern = _convertingClipPath ? nullptr : patternForPaint(inheritedStyle.fill);
  auto strokePattern = _convertingClipPath ? nullptr : patternForPaint(inheritedStyle.stroke);
  bool shape = tag == "path" || tag == "rect" || tag == "circle" || tag == "ellipse" ||
               tag == "line" || tag == "polygon" || tag == "polyline";
  if (shape && shadowOnlyType == ShadowOnlyType::None && (fillPattern || strokePattern)) {
    // Fill and stroke are independent paints. Their opacity applies after compositing the tile
    // content; the element's transform, opacity and effects stay on the common outer layer.
    for (bool stroke : {false, true}) {
      auto pattern = stroke ? strokePattern : fillPattern;
      if (pattern) {
        auto paint = convertPatternPaint(element, pattern, inheritedStyle, stroke, depth + 1);
        if (paint) layer->children.push_back(paint);
      } else {
        auto style = inheritedStyle;
        if (stroke) style.fill = "none";
        else
          style.stroke = "none";
        auto paint = _document->makeNode<Layer>();
        convertChildren(element, paint->contents, style);
        layer->children.push_back(paint);
      }
    }
  } else {
    convertChildren(element, layer->contents, inheritedStyle, shadowOnlyType);
  }

  // HTMLImporter marks transform-animated inline-SVG leaf shapes with a private Group id and a
  // resolved pixel pivot. Wrapping the vector elements here lets the HTML animation builder emit
  // a scalar Group.rotation channel for pure rotations. The static position and anchor cancel,
  // so the wrapper is visually neutral before animation is applied.
  std::string rotationGroupId = getAttribute(element, "pagx-rotation-group");
  float rotationOriginX = 0.0f;
  float rotationOriginY = 0.0f;
  if (!rotationGroupId.empty() &&
      ParseFiniteFloat(getAttribute(element, "pagx-rotation-origin-x"), &rotationOriginX) &&
      ParseFiniteFloat(getAttribute(element, "pagx-rotation-origin-y"), &rotationOriginY) &&
      !layer->contents.empty()) {
    auto* rotationGroup = _document->makeNode<Group>(rotationGroupId);
    rotationGroup->anchor = {rotationOriginX, rotationOriginY};
    rotationGroup->position = rotationGroup->anchor;
    rotationGroup->elements = std::move(layer->contents);
    layer->contents.push_back(rotationGroup);
  }
}

Layer* SVGParserContext::wrapMarkers(Layer* layer, const std::shared_ptr<DOMNode>& element,
                                     const InheritedStyle& inheritedStyle) {
  // Expand SVG marker references into additional child layers.
  if (!_convertingClipPath &&
      (!inheritedStyle.markerStart.empty() || !inheritedStyle.markerMid.empty() ||
       !inheritedStyle.markerEnd.empty())) {
    auto markerLayers = expandMarkers(element, inheritedStyle);
    if (!markerLayers.empty()) {
      // Wrap the shape layer and marker layers in a group layer.
      auto wrapperLayer = _document->makeNode<Layer>();
      wrapperLayer->id = std::move(layer->id);
      wrapperLayer->matrix = layer->matrix;
      wrapperLayer->alpha = layer->alpha;
      wrapperLayer->blendMode = layer->blendMode;
      wrapperLayer->mask = layer->mask;
      wrapperLayer->maskType = layer->maskType;
      wrapperLayer->filters = std::move(layer->filters);
      wrapperLayer->styles = std::move(layer->styles);
      layer->id.clear();
      layer->matrix = Matrix::Identity();
      layer->alpha = 1.0f;
      layer->blendMode = BlendMode::Normal;
      layer->mask = nullptr;
      layer->filters.clear();
      layer->styles.clear();
      wrapperLayer->children.push_back(layer);
      for (auto* markerLayer : markerLayers) {
        wrapperLayer->children.push_back(markerLayer);
      }
      layer = wrapperLayer;
    }
  }
  return layer;
}

struct SVGMarkerVertex {
  Point point = {};
  Point incoming = {};
  Point outgoing = {};
  size_t subpath = 0;
};

static Point Direction(const Point& from, const Point& to) {
  float x = to.x - from.x;
  float y = to.y - from.y;
  float length = std::hypot(x, y);
  return length == 0 ? Point{} : Point{x / length, y / length};
}

static bool NoDirection(const Point& direction) {
  return direction.x == 0 && direction.y == 0;
}

static std::vector<MarkerPoint> MarkerVertices(const PathData& path,
                                               const std::vector<size_t>& commandEnds) {
  std::vector<SVGMarkerVertex> vertices;
  const auto& verbs = path.verbs();
  const auto& points = path.points();
  size_t verbIndex = 0;
  size_t pointIndex = 0;
  size_t subpath = 0;
  for (size_t end : commandEnds) {
    if (verbIndex >= verbs.size() || end > verbs.size()) break;
    if (verbs[verbIndex] == PathVerb::Move) {
      subpath = vertices.size();
      vertices.push_back({points[pointIndex], {}, {}, subpath});
      ++pointIndex;
      ++verbIndex;
      continue;
    }
    if (vertices.empty()) break;
    Point start = vertices.back().point;
    std::vector<Point> segmentPoints = {start};
    while (verbIndex < end) {
      auto verb = verbs[verbIndex++];
      if (verb == PathVerb::Close) {
        segmentPoints.push_back(vertices[subpath].point);
      } else {
        int count = PathData::PointsPerVerb(verb);
        for (int i = 0; i < count; ++i) segmentPoints.push_back(points[pointIndex++]);
      }
    }
    Point finish = segmentPoints.back();
    Point outgoing = {};
    Point incoming = {};
    for (size_t i = 1; i < segmentPoints.size() && NoDirection(outgoing); ++i) {
      outgoing = Direction(start, segmentPoints[i]);
    }
    for (size_t i = segmentPoints.size() - 1; i > 0 && NoDirection(incoming); --i) {
      incoming = Direction(segmentPoints[i - 1], finish);
    }
    vertices.back().outgoing = outgoing;
    vertices.push_back({finish, incoming, {}, subpath});
    if (verbs[end - 1] == PathVerb::Close) {
      vertices[subpath].incoming = incoming;
      vertices.back().outgoing = vertices[subpath].outgoing;
    }
  }
  std::vector<MarkerPoint> result;
  for (size_t i = 0; i < vertices.size(); ++i) {
    auto in = vertices[i].incoming;
    auto out = vertices[i].outgoing;
    // SVG borrows directionality from adjacent non-zero segments in the same subpath.
    for (size_t j = i; NoDirection(in) && j > vertices[i].subpath; --j) {
      in = vertices[j - 1].incoming;
    }
    for (size_t j = i + 1;
         NoDirection(out) && j < vertices.size() && vertices[j].subpath == vertices[i].subpath;
         ++j) {
      out = vertices[j].outgoing;
    }
    if (NoDirection(in)) in = out;
    if (NoDirection(out)) out = in;
    float a = std::atan2(in.y, in.x);
    float b = std::atan2(out.y, out.x);
    if (std::abs(a - b) > static_cast<float>(M_PI)) {
      if (a < b) a += 2 * static_cast<float>(M_PI);
      else
        b += 2 * static_cast<float>(M_PI);
    }
    result.push_back({vertices[i].point.x, vertices[i].point.y, (a + b) * .5f});
  }
  return result;
}

std::vector<Layer*> SVGParserContext::expandMarkers(const std::shared_ptr<DOMNode>& element,
                                                    const InheritedStyle& inheritedStyle) {
  std::vector<Layer*> layers;
  std::vector<size_t> commands;
  PathData data;
  if (element->name == "path") {
    data = PathDataFromSVGString(getAttribute(element, "d"), &commands);
  } else if (element->name == "polyline" || element->name == "polygon") {
    data = parsePoints(getAttribute(element, "points"), element->name == "polygon");
  } else if (element->name == "line") {
    data.moveTo(parseLength(getAttribute(element, "x1"), _viewBoxWidth),
                parseLength(getAttribute(element, "y1"), _viewBoxHeight));
    data.lineTo(parseLength(getAttribute(element, "x2"), _viewBoxWidth),
                parseLength(getAttribute(element, "y2"), _viewBoxHeight));
  } else {
    return layers;
  }
  if (commands.empty()) {
    for (size_t i = 0; i < data.verbs().size(); ++i) commands.push_back(i + 1);
  }
  auto vertices = MarkerVertices(data, commands);
  if (vertices.empty()) return layers;
  float strokeWidth =
      inheritedStyle.strokeWidth.empty()
          ? 1
          : parseLength(inheritedStyle.strokeWidth,
                        std::hypot(_viewBoxWidth, _viewBoxHeight) / std::sqrt(2.0f));
  auto start = resolveUrl(inheritedStyle.markerStart);
  auto mid = resolveUrl(inheritedStyle.markerMid);
  auto end = resolveUrl(inheritedStyle.markerEnd);
  auto bounds = getShapeBounds(element);
  if (!start.empty()) {
    auto marker =
        createMarkerLayer(start, vertices.front(), strokeWidth, inheritedStyle, bounds, true);
    if (marker != nullptr) layers.push_back(marker);
  }
  if (!mid.empty()) {
    for (size_t i = 1; i + 1 < vertices.size(); ++i) {
      auto marker = createMarkerLayer(mid, vertices[i], strokeWidth, inheritedStyle, bounds, false);
      if (marker != nullptr) layers.push_back(marker);
    }
  }
  if (!end.empty()) {
    auto marker =
        createMarkerLayer(end, vertices.back(), strokeWidth, inheritedStyle, bounds, false);
    if (marker != nullptr) layers.push_back(marker);
  }
  return layers;
}

Layer* SVGParserContext::createMarkerLayer(const std::string& markerId, const MarkerPoint& point,
                                           float strokeWidth, const InheritedStyle& inheritedStyle,
                                           const Rect& bounds, bool isStart) {
  auto it = _defs.find(markerId);
  if (it == _defs.end() || it->second->name != "marker") return nullptr;
  auto def = it->second;
  if (_effectStack.count(def.get()) || _effectStack.size() >= MAX_SVG_RECURSION_DEPTH) {
    _document->errors.push_back("svg: cyclic or excessively nested marker reference");
    return nullptr;
  }
  float width = parseLength(getAttribute(def, "markerWidth", "3"), _viewBoxWidth);
  float height = parseLength(getAttribute(def, "markerHeight", "3"), _viewBoxHeight);
  auto viewBox = parseViewBox(getAttribute(def, "viewBox"));
  auto mapping = Matrix::Identity();
  if (viewBox.size() == 4 && viewBox[2] > 0 && viewBox[3] > 0) {
    mapping =
        ComputeViewBoxMatrix(viewBox, width, height, getAttribute(def, "preserveAspectRatio"));
  }
  Point ref = {parseLength(getAttribute(def, "refX"), viewBox.size() == 4 ? viewBox[2] : width),
               parseLength(getAttribute(def, "refY"), viewBox.size() == 4 ? viewBox[3] : height)};
  ref = mapping.mapPoint(ref);
  auto orient = getAttribute(def, "orient", "0");
  float angle = parseLength(orient, 1);
  if (orient == "auto" || orient == "auto-start-reverse") {
    angle = point.angle * 180 / static_cast<float>(M_PI);
    if (isStart && orient == "auto-start-reverse") angle += 180;
  } else if (orient.find("rad") != std::string::npos && orient.find("grad") == std::string::npos) {
    angle *= 180 / static_cast<float>(M_PI);
  } else if (orient.find("grad") != std::string::npos) {
    angle *= .9f;
  } else if (orient.find("turn") != std::string::npos) {
    angle *= 360;
  }
  float scale =
      getAttribute(def, "markerUnits", "strokeWidth") == "userSpaceOnUse" ? 1 : strokeWidth;
  if (scale <= 0 || width <= 0 || height <= 0) return nullptr;
  auto savedFill = _contextFill;
  auto savedStroke = _contextStroke;
  SVGValueScope<Rect> boundsScope(_contextBounds);
  SVGValueScope<Point> viewportScope(_contextViewport);
  SVGValueScope<Matrix> contextScope(_contextPaintTransform);
  _contextBounds = bounds;
  _contextViewport = {_viewBoxWidth, _viewBoxHeight};
  auto markerMatrix = Matrix::Translate(point.x, point.y) * Matrix::Rotate(angle) *
                      Matrix::Scale(scale, scale) * Matrix::Translate(-ref.x, -ref.y);
  _contextPaintTransform = markerMatrix;
  _contextFill = inheritedStyle.fill.empty() ? "black" : inheritedStyle.fill;
  _contextStroke = inheritedStyle.stroke.empty() ? "none" : inheritedStyle.stroke;
  if (_contextFill == "currentColor") _contextFill = inheritedStyle.color;
  if (_contextStroke == "currentColor") _contextStroke = inheritedStyle.color;
  _effectStack.insert(def.get());
  auto viewport = convertViewport(def, definitionStyle(def), width, height,
                                  static_cast<int>(_effectStack.size()));
  _effectStack.erase(def.get());
  _contextFill = savedFill;
  _contextStroke = savedStroke;
  if (viewport == nullptr) return nullptr;
  viewport->matrix = markerMatrix;
  return viewport;
}

void SVGParserContext::convertChildren(const std::shared_ptr<DOMNode>& element,
                                       std::vector<Element*>& contents,
                                       const InheritedStyle& inheritedStyle,
                                       ShadowOnlyType shadowOnlyType) {
  const auto& tag = element->name;

  // Handle text element specially - it returns a Group with Text.
  if (tag == "text") {
    auto textGroup = convertText(element, inheritedStyle);
    if (textGroup) {
      parseCustomData(element, textGroup);
      contents.push_back(textGroup);
    }
    return;
  }

  // Check if this is a use element referencing an image, or a direct image element.
  // In that case, we don't add fill/stroke because the image already has its own fill.
  bool skipFillStroke = false;
  if (tag == "image") {
    skipFillStroke = true;
  } else if (tag == "use") {
    std::string refId = resolveUrl(getHrefAttribute(element));
    auto it = _elementsById.find(refId);
    if (it != _elementsById.end() && it->second->name == "image") {
      skipFillStroke = true;
    }
  }

  auto shapeElement = convertElement(element);
  if (shapeElement) {
    contents.push_back(shapeElement);
  }

  if (!skipFillStroke) {
    if (shadowOnlyType == ShadowOnlyType::DropShadow) {
      // For shadowOnly DropShadow filters, we need to add a fill to provide a source for the shadow.
      // The DropShadowFilter generates shadow based on the layer's content alpha channel.
      // We use black (alpha=1) as the fill color since the actual shadow color is determined
      // by the DropShadowFilter's color property, not the fill color.
      auto fillNode = _document->makeNode<Fill>();
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = {0, 0, 0, 1, ColorSpace::SRGB};
      fillNode->color = solidColor;
      contents.push_back(fillNode);
    } else if (shadowOnlyType == ShadowOnlyType::InnerShadow) {
      // For shadowOnly InnerShadow filters, no fill is needed.
      // The InnerShadowFilter draws shadow inside the layer's alpha boundary,
      // using only the shape geometry as the clipping region.
    } else {
      // For <use> elements, the fill/stroke on the referenced element should be inherited by the
      // use instance. Since addFillStroke reads fill/stroke from `element` (the use element), we
      // overlay the referenced element's fill/stroke onto an extended inherited style so the
      // "use inherits referenced fill="none"" case is handled correctly.
      InheritedStyle effectiveStyle = inheritedStyle;
      if (tag == "use") {
        std::string refId = resolveUrl(getHrefAttribute(element));
        auto it = _defs.find(refId);
        if (it != _defs.end()) {
          std::string refFill = getAttribute(it->second, "fill");
          if (!refFill.empty()) {
            effectiveStyle.fill = refFill;
          }
          std::string refStroke = getAttribute(it->second, "stroke");
          if (!refStroke.empty()) {
            effectiveStyle.stroke = refStroke;
          }
        }
      }
      addFillStroke(element, contents, effectiveStyle);
    }
  }
}
Element* SVGParserContext::convertElement(const std::shared_ptr<DOMNode>& element) {
  const auto& tag = element->name;

  Element* result = nullptr;
  if (tag == "rect") {
    result = convertRect(element);
  } else if (tag == "circle") {
    result = convertCircle(element);
  } else if (tag == "ellipse") {
    result = convertEllipse(element);
  } else if (tag == "line") {
    result = convertLine(element);
  } else if (tag == "polyline") {
    result = convertPolyline(element);
  } else if (tag == "polygon") {
    result = convertPolygon(element);
  } else if (tag == "path") {
    result = convertPath(element);
  } else if (tag == "use") {
    result = convertUse(element);
  } else if (tag == "image") {
    result = convertImage(element);
  }
  if (result) {
    parseCustomData(element, result);
  }
  return result;
}
Element* SVGParserContext::convertRect(const std::shared_ptr<DOMNode>& element) {
  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
  float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
  float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
  float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
  float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);

  if (rx == 0) {
    rx = ry;
  }
  if (ry == 0) {
    ry = rx;
  }

  auto rect = _document->makeNode<Rectangle>();
  rect->position.x = x + width / 2;
  rect->position.y = y + height / 2;
  rect->size.width = width;
  rect->size.height = height;
  rect->roundness = std::max(rx, ry);

  return rect;
}
Element* SVGParserContext::convertCircle(const std::shared_ptr<DOMNode>& element) {
  float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
  float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
  float r = parseLength(getAttribute(element, "r"), _viewBoxWidth);

  auto ellipse = _document->makeNode<Ellipse>();
  ellipse->position.x = cx;
  ellipse->position.y = cy;
  ellipse->size.width = r * 2;
  ellipse->size.height = r * 2;

  return ellipse;
}
Element* SVGParserContext::convertEllipse(const std::shared_ptr<DOMNode>& element) {
  float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
  float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
  float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
  float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);

  auto ellipse = _document->makeNode<Ellipse>();
  ellipse->position.x = cx;
  ellipse->position.y = cy;
  ellipse->size.width = rx * 2;
  ellipse->size.height = ry * 2;

  return ellipse;
}
Element* SVGParserContext::convertLine(const std::shared_ptr<DOMNode>& element) {
  float x1 = parseLength(getAttribute(element, "x1"), _viewBoxWidth);
  float y1 = parseLength(getAttribute(element, "y1"), _viewBoxHeight);
  float x2 = parseLength(getAttribute(element, "x2"), _viewBoxWidth);
  float y2 = parseLength(getAttribute(element, "y2"), _viewBoxHeight);

  auto path = _document->makeNode<Path>();
  auto pathData = _document->makeNode<PathData>();
  pathData->moveTo(x1, y1);
  pathData->lineTo(x2, y2);
  if (!pathData->isEmpty()) {
    registerPathDataResource(pathData);
    path->data = pathData;
  }

  return path;
}
Element* SVGParserContext::convertPolyline(const std::shared_ptr<DOMNode>& element) {
  auto path = _document->makeNode<Path>();
  auto pathDataNode = _document->makeNode<PathData>();
  *pathDataNode = parsePoints(getAttribute(element, "points"), false);
  if (!pathDataNode->isEmpty()) {
    registerPathDataResource(pathDataNode);
    path->data = pathDataNode;
  }
  return path;
}
Element* SVGParserContext::convertPolygon(const std::shared_ptr<DOMNode>& element) {
  auto path = _document->makeNode<Path>();
  auto pathDataNode = _document->makeNode<PathData>();
  *pathDataNode = parsePoints(getAttribute(element, "points"), true);
  if (!pathDataNode->isEmpty()) {
    registerPathDataResource(pathDataNode);
    path->data = pathDataNode;
  }
  return path;
}
Element* SVGParserContext::convertPath(const std::shared_ptr<DOMNode>& element) {
  auto path = _document->makeNode<Path>();
  std::string d = getAttribute(element, "d");
  if (!d.empty()) {
    auto cached = _pathDataCache.find(d);
    if (cached != _pathDataCache.end()) {
      path->data = cached->second;
      return path;
    }
    auto pathDataNode = _document->makeNode<PathData>();
    *pathDataNode = PathDataFromSVGString(d);
    if (!pathDataNode->isEmpty()) {
      registerPathDataResource(pathDataNode);
      path->data = pathDataNode;
      _pathDataCache[d] = pathDataNode;
    }
  }
  return path;
}
// SVG default whitespace handling: newlines and tabs become spaces, consecutive spaces collapse
// to one, and leading/trailing spaces are trimmed.
static std::string NormalizeTextWhitespace(const std::string& text) {
  std::string collapsed = text;
  for (auto& ch : collapsed) {
    if (ch == '\n' || ch == '\r' || ch == '\t') {
      ch = ' ';
    }
  }
  std::string normalized;
  normalized.reserve(collapsed.size());
  bool previousWasSpace = true;
  for (char ch : collapsed) {
    if (ch == ' ') {
      if (!previousWasSpace) {
        normalized += ch;
      }
      previousWasSpace = true;
    } else {
      normalized += ch;
      previousWasSpace = false;
    }
  }
  if (!normalized.empty() && normalized.back() == ' ') {
    normalized.pop_back();
  }
  return normalized;
}

// SVG font-family may list fallbacks ("A, B"); PAGX stores a single family, so keep the first.
static std::string FirstFontFamily(const std::string& value) {
  std::string first = value.substr(0, value.find(','));
  size_t start = first.find_first_not_of(" \t\r\n");
  size_t end = first.find_last_not_of(" \t\r\n");
  if (start == std::string::npos) {
    return {};
  }
  first = first.substr(start, end - start + 1);
  if (first.size() >= 2 && (first.front() == '\'' || first.front() == '"') &&
      first.back() == first.front()) {
    first = first.substr(1, first.size() - 2);
  }
  return first;
}

// A Text run owns exactly one solid paint. Gradients, patterns and "none" need the element-level
// path (addFillStroke), so runs using them stay merged with the line.
static bool IsSolidTextPaint(const std::string& paint) {
  return !paint.empty() && paint != "none" && paint.rfind("url(", 0) != 0;
}

// A paint string that references a gradient / pattern definition.
static bool IsUrlPaint(const std::string& paint) {
  return paint.rfind("url(", 0) == 0;
}

Group* SVGParserContext::convertText(const std::shared_ptr<DOMNode>& element,
                                     const InheritedStyle& inheritedStyle) {
  auto group = _document->makeNode<Group>();

  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);

  // Resolve font size early so that em-based dx/dy can be computed correctly.
  std::string fontSizeStr = getAttribute(element, "font-size");
  if (fontSizeStr.empty()) {
    fontSizeStr = inheritedStyle.fontSize;
  }
  float currentFontSize =
      fontSizeStr.empty() ? DEFAULT_FONT_SIZE : parseLength(fontSizeStr, _viewBoxHeight);

  // Parse dx/dy offsets. SVG dx/dy provide relative offsets to the text position.
  x += parseLengthEm(getAttribute(element, "dx"), _viewBoxWidth, currentFontSize);
  y += parseLengthEm(getAttribute(element, "dy"), _viewBoxHeight, currentFontSize);

  // Parse text-anchor attribute for horizontal alignment (use inherited if not set).
  // SVG values: start (default), middle, end.
  std::string anchor = getAttribute(element, "text-anchor");
  if (anchor.empty()) {
    anchor = inheritedStyle.textAnchor;
  }

  // Illustrator-style exports position glyphs with explicit x/y on every <tspan> and encode line
  // breaks as a jump to a new baseline y. Walk children with a pen position and split the content
  // into lines whenever the baseline moves by more than half the font size, so each line keeps
  // its own explicit origin. Concatenating everything into a single run instead would lay
  // following lines out horizontally and overflow the text bounds.
  TextWalkState state;
  state.currentX = x;
  state.currentY = y;
  state.fontSize = currentFontSize;
  collectTextRuns(element, &state, inheritedStyle);

  // Collect the emitted runs: one per detected line, or a single combined run when a
  // <textPath> child turns the text into path-following text.
  std::vector<TextLine> emittedRuns;
  if (state.textPathElement) {
    auto normalized = NormalizeTextWhitespace(state.textContent);
    if (!normalized.empty()) {
      emittedRuns.push_back(TextLine{x, y, normalized});
    }
  } else {
    for (const auto& line : state.lines) {
      auto normalized = NormalizeTextWhitespace(line.text);
      if (!normalized.empty()) {
        emittedRuns.push_back(
            TextLine{line.startX, line.baseline, normalized, line.fill, line.fillOpacity});
      }
    }
  }

  bool uniformFill = true;
  bool allRunsNone = false;
  std::string groupFill = {};
  // Gradient / pattern reference declared by the runs (a tspan may be the only place a paint is
  // written), resolved into the group-level Fill instead of being dropped.
  std::string groupPaintRef = {};
  // Alpha of the group-level Fill, taken from the first run when every run agrees.
  float groupFillOpacity = 1.0f;
  if (!emittedRuns.empty()) {
    // Font family: element attribute > inherited style.
    std::string fontFamily = getAttribute(element, "font-family");
    if (fontFamily.empty()) {
      fontFamily = inheritedStyle.fontFamily;
    }
    fontFamily = FirstFontFamily(fontFamily);

    // Font weight: element attribute > inherited style.
    // SVG font-weight maps to fontStyle in PAGX (e.g., "Bold", "Light", "Black").
    std::string fontWeight = getAttribute(element, "font-weight");
    if (fontWeight.empty()) {
      fontWeight = inheritedStyle.fontWeight;
    }
    // Font style: element attribute > inherited style.
    std::string fontStyleAttr = getAttribute(element, "font-style");
    if (fontStyleAttr.empty()) {
      fontStyleAttr = inheritedStyle.fontStyle;
    }
    std::string fontStretch = getAttribute(element, "font-stretch");
    if (fontStretch.empty()) {
      fontStretch = inheritedStyle.fontStretch;
    }
    auto request = ParseCSSFontStyle(fontWeight, fontStyleAttr, fontStretch);
    auto fontStyleName = FontStyleRequestName(request);
    auto typeface = SystemFonts::MatchTypeface(fontFamily, request);
    if (typeface != nullptr) {
      fontFamily = typeface->fontFamily();
      fontStyleName = typeface->fontStyle();
    }

    // Letter spacing: element attribute > inherited style.
    std::string letterSpacing = getAttribute(element, "letter-spacing");
    if (letterSpacing.empty()) {
      letterSpacing = inheritedStyle.letterSpacing;
    }
    float letterSpacingValue =
        letterSpacing.empty() ? 0.0f : parseLength(letterSpacing, _viewBoxWidth);

    // Map SVG text-anchor to PAGX TextAnchor. SVG values: start (default), middle, end.
    auto textAnchorValue = TextAnchor::Start;
    if (anchor == "middle") {
      textAnchorValue = TextAnchor::Center;
    } else if (anchor == "end") {
      textAnchorValue = TextAnchor::End;
    }

    // Element-level fill; SVG defaults to black when nothing is specified.
    std::string elementFill = getAttribute(element, "fill");
    if (elementFill.empty()) {
      elementFill = inheritedStyle.fill;
    }
    if (elementFill.empty()) {
      elementFill = "#000000";
    }
    // A Text node carries a single paint, so runs with different fills need their own Fill.
    std::string firstFill = {};
    float firstFillOpacity = 1.0f;
    allRunsNone = !emittedRuns.empty();
    bool hasNoneRun = false;
    for (const auto& run : emittedRuns) {
      auto fill = run.fill.empty() ? elementFill : run.fill;
      if (fill == "none") {
        hasNoneRun = true;
        continue;
      }
      allRunsNone = false;
      if (firstFill.empty()) {
        firstFill = fill;
        firstFillOpacity = run.fillOpacity;
      } else if (fill != firstFill || run.fillOpacity != firstFillOpacity) {
        uniformFill = false;
        break;
      }
    }

    // A group-level Fill paints every preceding shape, so a run asking for "none" cannot share it:
    // with any painted run present the runs have to be emitted one by one, each carrying its own
    // paint. "All none" is handled by allRunsNone below.
    if (hasNoneRun && !allRunsNone) {
      uniformFill = false;
    }

    // Reference geometry for gradient / pattern paints: objectBoundingBox units resolve against
    // the text element's bounds, the same box the element-level fill would use.
    const Rect textBounds = getShapeBounds(element);

    for (const auto& run : emittedRuns) {
      auto text = _document->makeNode<Text>();
      text->position = {run.startX, run.baseline};
      text->text = run.text;
      if (!fontFamily.empty()) {
        text->fontFamily = fontFamily;
      }
      text->fontSize = currentFontSize;
      // SVG <text> y attribute specifies the alphabetic baseline position.
      text->baseline = TextBaseline::Alphabetic;
      text->fontStyle = fontStyleName;
      text->fauxItalic = request.slant != CSSFontSlant::Normal;
      if (!letterSpacing.empty()) {
        text->letterSpacing = letterSpacingValue;
      }
      text->textAnchor = textAnchorValue;
      auto fill = run.fill.empty() ? elementFill : run.fill;
      if (!uniformFill && fill != "none") {
        auto runGroup = _document->makeNode<Group>();
        runGroup->elements.push_back(text);
        auto fillNode = _document->makeNode<Fill>();
        if (IsUrlPaint(fill)) {
          // A run may be the only place its paint is declared (a tspan gradient over an unfilled
          // <text>). Resolve the reference here; parseColor would read it as black.
          fillNode->color = getColorSourceForRef(resolveUrl(fill), textBounds);
        } else {
          auto solidColor = _document->makeNode<SolidColor>();
          solidColor->color = parseColor(fill);
          fillNode->color = solidColor;
        }
        fillNode->alpha = run.fillOpacity;
        runGroup->elements.push_back(fillNode);
        group->elements.push_back(runGroup);
      } else {
        group->elements.push_back(text);
      }
    }

    // A <textPath> child turns this run into path-following text. Emit the TextPath modifier
    // right after the Text so the resulting [Text, TextPath, Fill] ordering matches what the
    // PAGX renderer and HTML exporter expect for path text.
    if (state.textPathElement) {
      auto textPath = convertTextPath(state.textPathElement, element);
      if (textPath) {
        group->elements.push_back(textPath);
      }
    }

    // Runs may be the only place a paint is declared (a tspan fill with no <text> fill). When
    // every run agrees, use that paint for the group instead of the element default.
    if (uniformFill && !firstFill.empty()) {
      std::string elementFill = getAttribute(element, "fill");
      if (elementFill.empty()) {
        elementFill = inheritedStyle.fill;
      }
      if (elementFill.empty()) {
        elementFill = "#000000";
      }
      // The run's paint wins whenever it says something the element-level paint cannot: a
      // different colour, or the same colour with a different opacity (the element-level
      // addFillStroke would otherwise swallow the tspan's fill-opacity).
      float elementFillOpacity = 1.0f;
      std::string elementOpacityAttr = getAttribute(element, "fill-opacity");
      if (elementOpacityAttr.empty()) {
        elementOpacityAttr = inheritedStyle.fillOpacity;
      }
      if (!elementOpacityAttr.empty()) {
        elementFillOpacity = std::strtof(elementOpacityAttr.c_str(), nullptr);
      }
      bool paintDiffers = elementFill != firstFill || firstFillOpacity != elementFillOpacity;
      if (paintDiffers && IsSolidTextPaint(firstFill)) {
        groupFill = firstFill;
        groupFillOpacity = firstFillOpacity;
      } else if (paintDiffers && IsUrlPaint(firstFill)) {
        groupPaintRef = resolveUrl(firstFill);
        groupFillOpacity = firstFillOpacity;
      }
    }
  }

  if (!groupFill.empty()) {
    auto fillNode = _document->makeNode<Fill>();
    auto solidColor = _document->makeNode<SolidColor>();
    solidColor->color = parseColor(groupFill);
    fillNode->color = solidColor;
    fillNode->alpha = groupFillOpacity;
    group->elements.push_back(fillNode);
  } else if (!groupPaintRef.empty()) {
    // A tspan-only gradient: resolve the reference at the text bounds so the run's paint survives.
    if (auto* colorSource = getColorSourceForRef(groupPaintRef, getShapeBounds(element))) {
      auto fillNode = _document->makeNode<Fill>();
      fillNode->color = colorSource;
      fillNode->alpha = groupFillOpacity;
      group->elements.push_back(fillNode);
    }
  }
  // Every run asking for "none" must stay unpainted; the element default would otherwise fill them.
  bool includeFill = uniformFill && groupFill.empty() && groupPaintRef.empty() && !allRunsNone;
  addFillStroke(element, group->elements, inheritedStyle, includeFill);
  return group;
}

void SVGParserContext::collectTextRuns(const std::shared_ptr<DOMNode>& element,
                                       TextWalkState* state, const InheritedStyle& parentStyle) {
  // Only an explicit x on THIS element anchors the text that follows: a tspan without x continues
  // the previous run's advance, which the importer cannot measure, so a fill split there would
  // start the new run at a stale pen position and overlap the previous one.
  const bool anchored = !getAttribute(element, "x").empty();
  auto child = element->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Text) {
      InheritedStyle childStyle = computeInheritedStyle(child, parentStyle);
      // An unresolved fill means the SVG default applies, which is still a concrete paint and
      // must be comparable with an explicit fill on a later run.
      auto fill = childStyle.fill.empty() ? std::string("#000000") : childStyle.fill;
      // Bare text flows at the current pen position: it joins the line of the previous run,
      // or opens the first line at the <text> element origin.
      bool opensLine = state->currentLineIndex < 0 ||
                       fabs(state->currentY - state->lines[state->currentLineIndex].baseline) >
                           state->fontSize * 0.5f;
      // A fill change inside one visual line also opens a run, so each Text keeps one paint.
      // fill-opacity lives on the element that owns the run (the <text> or <tspan>), not on the
      // text node being visited.
      std::string fillOpacityAttr = getAttribute(element, "fill-opacity");
      if (fillOpacityAttr.empty()) {
        fillOpacityAttr = parentStyle.fillOpacity;
      }
      float fillOpacity = 1.0f;
      if (!fillOpacityAttr.empty()) {
        fillOpacity = std::strtof(fillOpacityAttr.c_str(), nullptr);
      }
      auto* currentLine = opensLine ? nullptr : &state->lines[state->currentLineIndex];
      bool fillChanged = currentLine != nullptr && currentLine->fill != fill && anchored &&
                         IsSolidTextPaint(fill) && IsSolidTextPaint(currentLine->fill);
      bool opacityChanged = currentLine != nullptr && currentLine->fillOpacity != fillOpacity &&
                            anchored && IsSolidTextPaint(fill);
      if (opensLine || fillChanged || opacityChanged) {
        state->lines.push_back(TextLine{state->currentX, state->currentY, "", fill, fillOpacity});
        state->currentLineIndex = static_cast<int>(state->lines.size()) - 1;
        currentLine = &state->lines.back();
      }
      currentLine->text += child->name;
      state->textContent += child->name;
    } else if (child->name == "tspan") {
      // A tspan's explicit x/y replace the pen position (absolute in the <text> element's
      // coordinate space); dx/dy shift it. Nested tspans continue the walk: Illustrator wraps
      // whole lines in an outer tspan while the inner ones carry the actual positions.
      InheritedStyle childStyle = computeInheritedStyle(child, parentStyle);
      auto xAttribute = getAttribute(child, "x");
      auto yAttribute = getAttribute(child, "y");
      if (!xAttribute.empty()) {
        state->currentX = parseLength(xAttribute, _viewBoxWidth);
      } else {
        state->currentX += parseLengthEm(getAttribute(child, "dx"), _viewBoxWidth, state->fontSize);
      }
      if (!yAttribute.empty()) {
        state->currentY = parseLength(yAttribute, _viewBoxHeight);
      } else {
        state->currentY +=
            parseLengthEm(getAttribute(child, "dy"), _viewBoxHeight, state->fontSize);
      }
      collectTextRuns(child, state, childStyle);
    } else if (child->name == "textPath") {
      // <textPath> places the run along a referenced path; SVG ignores x/y on its inner
      // tspans, so no line splitting applies. Reuse the recursive walk to collect every
      // descendant text node into the combined content buffer; line entries it may produce
      // are discarded because the textPath emission path in convertText reads textContent
      // only. The path geometry and offset descriptors are converted separately into a
      // TextPath modifier sibling below.
      state->textPathElement = child;
      collectTextRuns(child, state, computeInheritedStyle(child, parentStyle));
    }
    child = child->getNextSibling();
  }
}

TextPath* SVGParserContext::convertTextPath(const std::shared_ptr<DOMNode>& textPathElement,
                                            const std::shared_ptr<DOMNode>& textElement) {
  std::string refId = resolveUrl(getHrefAttribute(textPathElement));
  if (refId.empty()) {
    return nullptr;
  }
  auto it = _elementsById.find(refId);
  if (it == _elementsById.end() || it->second->name != "path") {
    return nullptr;
  }
  std::string d = getAttribute(it->second, "d");
  if (d.empty()) {
    return nullptr;
  }
  auto pathData = _document->makeNode<PathData>();
  *pathData = PathDataFromSVGString(d);
  if (pathData->isEmpty()) {
    return nullptr;
  }
  registerPathDataResource(pathData);

  auto textPath = _document->makeNode<TextPath>();
  textPath->path = pathData;

  // startOffset shifts the text start along the path. SVG allows a length or a percentage of
  // the total path length; parseLength resolves the percentage against the measured length.
  std::string startOffset = getAttribute(textPathElement, "startOffset");
  float pathLength = computePathTotalLength(it->second);
  if (!startOffset.empty()) {
    textPath->firstMargin = parseLength(startOffset, pathLength);
  }

  // textLength + lengthAdjust="spacing" stretches the run to fill a fixed span: PAGX models this
  // as forceAlignment, which redistributes glyph spacing across the path region between the
  // first and last margins. Recover lastMargin so the stretched span ends where SVG places it.
  std::string textLength = getAttribute(textElement, "textLength");
  std::string lengthAdjust = getAttribute(textElement, "lengthAdjust");
  if (!textLength.empty() && (lengthAdjust.empty() || lengthAdjust == "spacing")) {
    textPath->forceAlignment = true;
    float span = parseLength(textLength, pathLength);
    if (span > 0 && pathLength > 0) {
      float lastMargin = pathLength - textPath->firstMargin - span;
      if (lastMargin > 0) {
        textPath->lastMargin = lastMargin;
      }
    }
  }

  return textPath;
}
Element* SVGParserContext::convertUse(const std::shared_ptr<DOMNode>& element) {
  std::string refId = resolveUrl(getHrefAttribute(element));
  if (refId.empty() || _useStack.count(refId) > 0) {
    return nullptr;
  }
  auto it = _elementsById.find(refId);
  if (it == _elementsById.end()) {
    return nullptr;
  }

  // Parse position offset from use element.
  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);

  // Check if referenced element is an image.
  if (it->second->name == "image") {
    std::string imageHref = getHrefAttribute(it->second);
    if (imageHref.empty()) {
      return nullptr;
    }

    // Get image dimensions from the referenced image element.
    // Note: The transform on the use element is handled by convertToLayer,
    // which sets it on the Layer's matrix. So here we just use the original
    // image dimensions without applying the transform again.
    float imageWidth = parseLength(getAttribute(it->second, "width"), _viewBoxWidth);
    float imageHeight = parseLength(getAttribute(it->second, "height"), _viewBoxHeight);
    x += parseLength(getAttribute(it->second, "x"), _viewBoxWidth);
    y += parseLength(getAttribute(it->second, "y"), _viewBoxHeight);
    return buildImageGroup(imageHref, x, y, imageWidth, imageHeight,
                           getAttribute(it->second, "preserveAspectRatio"));
  }

  if (_options.expandUseReferences) {
    _useStack.insert(refId);
    auto node = convertElement(it->second);
    _useStack.erase(refId);
    if (node) {
      if (x != 0 || y != 0) {
        // Wrap in a group with translation.
        auto group = _document->makeNode<Group>();
        group->position = {x, y};
        group->elements.push_back(node);
        return group;
      }
    }
    return node;
  }

  // For non-expanded use references, just create an empty group for now.
  auto group = _document->makeNode<Group>();
  // group->name (removed) = "_useRef:" + refId;
  return group;
}
// Maps a viewBox (minX minY width height) into a viewport of size (vpW × vpH) honouring the SVG
// preserveAspectRatio rules ("[defer] <align> [meet|slice]", default "xMidYMid meet"). The returned
// matrix converts points from viewBox coordinates into the viewport's local space.
static Matrix ComputeViewBoxMatrix(const std::vector<float>& viewBox, float vpW, float vpH,
                                   const std::string& preserveAspectRatio) {
  float vbX = viewBox[0];
  float vbY = viewBox[1];
  float vbW = viewBox[2];
  float vbH = viewBox[3];

  std::string align = "xMidYMid";
  std::string meetOrSlice = "meet";
  {
    std::istringstream iss(preserveAspectRatio);
    std::vector<std::string> tokens;
    std::string token;
    while (iss >> token) {
      tokens.push_back(token);
    }
    size_t i = 0;
    if (i < tokens.size() && tokens[i] == "defer") {
      i++;
    }
    if (i < tokens.size()) {
      align = tokens[i++];
    }
    if (i < tokens.size()) {
      meetOrSlice = tokens[i++];
    }
  }

  float scaleX = vpW / vbW;
  float scaleY = vpH / vbH;
  if (align != "none") {
    float uniform = (meetOrSlice == "slice") ? std::max(scaleX, scaleY) : std::min(scaleX, scaleY);
    scaleX = uniform;
    scaleY = uniform;
  }

  float tx = -vbX * scaleX;
  float ty = -vbY * scaleY;
  if (align.find("xMid") != std::string::npos) {
    tx += (vpW - vbW * scaleX) / 2.0f;
  } else if (align.find("xMax") != std::string::npos) {
    tx += vpW - vbW * scaleX;
  }
  if (align.find("YMid") != std::string::npos) {
    ty += (vpH - vbH * scaleY) / 2.0f;
  } else if (align.find("YMax") != std::string::npos) {
    ty += vpH - vbH * scaleY;
  }
  return Matrix::Translate(tx, ty) * Matrix::Scale(scaleX, scaleY);
}

Layer* SVGParserContext::convertViewport(const std::shared_ptr<DOMNode>& element,
                                         const InheritedStyle& inheritedStyle, float width,
                                         float height, int depth, bool useInstance) {
  auto viewBox = parseViewBox(getAttribute(element, "viewBox"));
  if (width <= 0 || height <= 0 || (viewBox.size() == 4 && (viewBox[2] <= 0 || viewBox[3] <= 0))) {
    return nullptr;
  }
  auto viewport = _document->makeNode<Layer>();
  viewport->width = width;
  viewport->height = height;
  viewport->clipToBounds = getAttribute(element, "overflow") != "visible";
  auto content = _document->makeNode<Layer>();
  if (viewBox.size() == 4) {
    content->matrix =
        ComputeViewBoxMatrix(viewBox, width, height, getAttribute(element, "preserveAspectRatio"));
  }
  SVGValueScope<Matrix> contextScope(_contextPaintTransform);
  _contextPaintTransform = _contextPaintTransform * content->matrix;
  float savedWidth = _viewBoxWidth;
  float savedHeight = _viewBoxHeight;
  _viewBoxWidth = viewBox.size() == 4 ? viewBox[2] : width;
  _viewBoxHeight = viewBox.size() == 4 ? viewBox[3] : height;
  for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
    auto converted = convertToLayer(child, inheritedStyle, depth + 1);
    if (converted != nullptr) content->children.push_back(converted);
  }
  if (useInstance &&
      (_smilAnimations.count(element.get()) || !getAttribute(element, "mask").empty() ||
       !getAttribute(element, "clip-path").empty())) {
    auto* instance = _document->makeNode<Layer>();
    instance->children = std::move(content->children);
    instance = applyMaskReferences(instance, element, depth);
    registerAnimatedElement(element, instance);
    content->children.push_back(instance);
  }
  _viewBoxWidth = savedWidth;
  _viewBoxHeight = savedHeight;
  viewport->children.push_back(content);
  return viewport;
}

Layer* SVGParserContext::convertUseViewport(const std::shared_ptr<DOMNode>& useElement,
                                            const std::shared_ptr<DOMNode>& refElement,
                                            const InheritedStyle& inheritedStyle, int depth) {
  std::string refId = resolveUrl(getHrefAttribute(useElement));
  float x = parseLength(getAttribute(useElement, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(useElement, "y"), _viewBoxHeight);
  auto placement =
      Matrix::Translate(x, y) * MatrixFromSVGTransform(getAttribute(refElement, "transform"));
  SVGValueScope<Matrix> contextScope(_contextPaintTransform);
  _contextPaintTransform = _contextPaintTransform * placement;

  InheritedStyle refStyle = computeInheritedStyle(refElement, inheritedStyle);
  _useStack.insert(refId);
  float width = parseLength(
      getAttribute(useElement, "width", getAttribute(refElement, "width", "100%")), _viewBoxWidth);
  float height =
      parseLength(getAttribute(useElement, "height", getAttribute(refElement, "height", "100%")),
                  _viewBoxHeight);
  auto viewport = convertViewport(refElement, refStyle, width, height, depth, true);
  if (viewport != nullptr) viewport->matrix = placement;
  _useStack.erase(refId);
  return viewport;
}
// Builds a Rectangle + ImagePattern fill group rendering an image at the given box. Shared by the
// direct <image> element and <use> references to an image. The box (x, y, width, height) is in the
// element's own coordinate space; any transform on the host element is applied by the parent Layer.
Group* SVGParserContext::buildImageGroup(const std::string& imageHref, float x, float y,
                                         float width, float height,
                                         const std::string& preserveAspectRatio) {
  if (imageHref.empty() || width <= 0 || height <= 0) {
    return nullptr;
  }

  auto imageNode = registerImageResource(imageHref);
  if (!imageNode) {
    return nullptr;
  }

  auto rect = _document->makeNode<Rectangle>();
  rect->position.x = x + width / 2;
  rect->position.y = y + height / 2;
  rect->size.width = width;
  rect->size.height = height;

  auto pattern = _document->makeNode<ImagePattern>();
  pattern->image = imageNode;
  int imageWidth = 0;
  int imageHeight = 0;
  if (GetImageDimensions(imageNode, &imageWidth, &imageHeight)) {
    pattern->scaleMode = ScaleMode::None;
    pattern->matrix = Matrix::Translate(x, y) *
                      ComputeViewBoxMatrix(
                          {0, 0, static_cast<float>(imageWidth), static_cast<float>(imageHeight)},
                          width, height, preserveAspectRatio);
    auto imageBounds = ToTGFX(pattern->matrix).mapRect(tgfx::Rect::MakeWH(imageWidth, imageHeight));
    imageBounds.intersect(tgfx::Rect::MakeXYWH(x, y, width, height));
    rect->position = {imageBounds.centerX(), imageBounds.centerY()};
    rect->size = {imageBounds.width(), imageBounds.height()};
    // The geometry clips to the image viewport; sampling at image edges must clamp so that
    // enlarging a small bitmap does not introduce a transparent fringe inside the viewport.
    pattern->tileModeX = pattern->tileModeY = TileMode::Clamp;
  } else if (preserveAspectRatio == "none") {
    pattern->scaleMode = ScaleMode::Stretch;
  }

  auto fill = _document->makeNode<Fill>();
  fill->color = pattern;

  auto group = _document->makeNode<Group>();
  group->elements.push_back(rect);
  group->elements.push_back(fill);
  return group;
}
// Converts a direct <image> element into a Rectangle + ImagePattern fill group. The element's
// transform / clip-path / mask are handled by convertToLayer on the owning Layer.
Element* SVGParserContext::convertImage(const std::shared_ptr<DOMNode>& element) {
  std::string imageHref = getHrefAttribute(element);
  if (imageHref.empty()) {
    return nullptr;
  }
  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
  float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
  float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
  return buildImageGroup(imageHref, x, y, width, height,
                         getAttribute(element, "preserveAspectRatio"));
}
LinearGradient* SVGParserContext::convertLinearGradient(const std::shared_ptr<DOMNode>& element,
                                                        const Rect& shapeBounds) {
  auto gradient = _document->makeNode<LinearGradient>();

  gradient->id = getAttribute(element, "id");

  // Check gradientUnits - determines how gradient coordinates are interpreted.
  // Default is objectBoundingBox, meaning values are 0-1 ratios of the shape bounds.
  std::string gradientUnits = getAttribute(element, "gradientUnits", "objectBoundingBox");
  bool useObjectBoundingBox = (gradientUnits == "objectBoundingBox");

  // Parse gradient coordinates.
  float x1 =
      parseLength(getAttribute(element, "x1", "0%"), useObjectBoundingBox ? 1 : _viewBoxWidth);
  float y1 =
      parseLength(getAttribute(element, "y1", "0%"), useObjectBoundingBox ? 1 : _viewBoxHeight);
  float x2 =
      parseLength(getAttribute(element, "x2", "100%"), useObjectBoundingBox ? 1 : _viewBoxWidth);
  float y2 =
      parseLength(getAttribute(element, "y2", "0%"), useObjectBoundingBox ? 1 : _viewBoxHeight);

  // Parse gradientTransform.
  std::string gradientTransform = getAttribute(element, "gradientTransform");
  Matrix transformMatrix = MatrixFromSVGTransform(gradientTransform);

  gradient->startPoint = {x1, y1};
  gradient->endPoint = {x2, y2};
  // Preserve the complete paint-space mapping. Transforming only the endpoints changes the
  // gradient's perpendicular lines under non-uniform scale and skew.
  gradient->matrix = useObjectBoundingBox
                         ? Matrix::Translate(shapeBounds.x, shapeBounds.y) *
                               Matrix::Scale(shapeBounds.width, shapeBounds.height) *
                               transformMatrix
                         : transformMatrix;
  gradient->fitsToGeometry = false;

  // Parse stops.
  parseGradientStops(element, gradient->colorStops);

  return gradient;
}
RadialGradient* SVGParserContext::convertRadialGradient(const std::shared_ptr<DOMNode>& element,
                                                        const Rect& shapeBounds) {
  auto gradient = _document->makeNode<RadialGradient>();

  gradient->id = getAttribute(element, "id");

  // Check gradientUnits - determines how gradient coordinates are interpreted.
  std::string gradientUnits = getAttribute(element, "gradientUnits", "objectBoundingBox");
  bool useObjectBoundingBox = (gradientUnits == "objectBoundingBox");

  // Parse gradient coordinates.
  float cx =
      parseLength(getAttribute(element, "cx", "50%"), useObjectBoundingBox ? 1 : _viewBoxWidth);
  float cy =
      parseLength(getAttribute(element, "cy", "50%"), useObjectBoundingBox ? 1 : _viewBoxHeight);
  float r = parseLength(
      getAttribute(element, "r", "50%"),
      useObjectBoundingBox ? 1 : std::hypot(_viewBoxWidth, _viewBoxHeight) / std::sqrt(2.0f));

  // Parse gradientTransform.
  std::string gradientTransform = getAttribute(element, "gradientTransform");
  Matrix transformMatrix = MatrixFromSVGTransform(gradientTransform);

  gradient->center = {cx, cy};
  gradient->radius = r;
  gradient->matrix = useObjectBoundingBox
                         ? Matrix::Translate(shapeBounds.x, shapeBounds.y) *
                               Matrix::Scale(shapeBounds.width, shapeBounds.height) *
                               transformMatrix
                         : transformMatrix;
  gradient->fitsToGeometry = false;

  // Parse stops.
  parseGradientStops(element, gradient->colorStops);

  return gradient;
}
std::shared_ptr<DOMNode> SVGParserContext::patternForPaint(const std::string& paint) {
  auto value = paint == "context-fill"     ? _contextFill
               : paint == "context-stroke" ? _contextStroke
                                           : paint;
  auto found = _defs.find(resolveUrl(value));
  return found != _defs.end() && found->second->name == "pattern" ? found->second : nullptr;
}

Layer* SVGParserContext::convertPatternPaint(const std::shared_ptr<DOMNode>& element,
                                             const std::shared_ptr<DOMNode>& pattern,
                                             const InheritedStyle& style, bool stroke, int depth) {
  constexpr size_t MaxTiles = 16384;
  if (depth >= MAX_SVG_RECURSION_DEPTH || _effectStack.count(pattern.get())) {
    _document->errors.push_back("svg: cyclic or excessively nested pattern reference");
    return nullptr;
  }
  // Resolve each templated attribute independently. The first non-descriptive child list supplies
  // the content, including its original computed styles (the browser's paint-server template model).
  std::vector<std::shared_ptr<DOMNode>> chain;
  std::unordered_set<const DOMNode*> visited;
  auto current = pattern;
  std::shared_ptr<DOMNode> content;
  while (current) {
    if (!visited.insert(current.get()).second || chain.size() >= MAX_SVG_RECURSION_DEPTH) {
      _document->errors.push_back("svg: cyclic or excessively nested pattern template");
      return nullptr;
    }
    chain.push_back(current);
    if (!content) {
      for (auto child = current->getFirstChild(); child; child = child->getNextSibling()) {
        if (child->type == DOMNodeType::Element && child->name != "title" &&
            child->name != "desc" && child->name != "metadata") {
          content = current;
          break;
        }
      }
    }
    auto ref = _defs.find(resolveUrl(getHrefAttribute(current)));
    current = ref != _defs.end() && ref->second->name == "pattern" ? ref->second : nullptr;
  }
  if (!content) return nullptr;
  auto attribute = [&](const std::string& name, const std::string& fallback = "") {
    for (const auto& item : chain) {
      auto value = getAttribute(item, name);
      if (!value.empty()) return value;
    }
    return fallback;
  };
  const auto& paintValue = stroke ? style.stroke : style.fill;
  bool contextPaint = paintValue == "context-fill" || paintValue == "context-stroke";
  auto bounds = contextPaint ? _contextBounds : getShapeBounds(element);
  float viewportWidth = contextPaint ? _contextViewport.x : _viewBoxWidth;
  float viewportHeight = contextPaint ? _contextViewport.y : _viewBoxHeight;
  bool objectUnits = attribute("patternUnits", "objectBoundingBox") == "objectBoundingBox";
  bool objectContent = attribute("patternContentUnits", "userSpaceOnUse") == "objectBoundingBox";
  if ((objectUnits || objectContent) && bounds.isEmpty()) return nullptr;
  float unitW = objectUnits ? 1 : viewportWidth;
  float unitH = objectUnits ? 1 : viewportHeight;
  float x = parseLength(attribute("x", "0"), unitW);
  float y = parseLength(attribute("y", "0"), unitH);
  float width = parseLength(attribute("width"), unitW);
  float height = parseLength(attribute("height"), unitH);
  if (!(width > 0 && height > 0) || !std::isfinite(width) || !std::isfinite(height)) return nullptr;
  // Resolve tile metrics to user units before applying patternTransform. Unlike gradient vectors,
  // tiles establish real viewports whose aspect ratio must survive objectBoundingBox conversion.
  if (objectUnits) {
    x = bounds.x + x * bounds.width;
    y = bounds.y + y * bounds.height;
    width *= bounds.width;
    height *= bounds.height;
  }
  auto tileMatrix = MatrixFromSVGTransform(attribute("patternTransform"));
  if (contextPaint) {
    tgfx::Matrix inverse;
    if (!ToTGFX(_contextPaintTransform).invert(&inverse)) return nullptr;
    Matrix mapping = {inverse.getScaleX(), inverse.getSkewY(),      inverse.getSkewX(),
                      inverse.getScaleY(), inverse.getTranslateX(), inverse.getTranslateY()};
    tileMatrix = mapping * tileMatrix;
  }
  auto viewBox = parseViewBox(attribute("viewBox"));
  Matrix contentMatrix = Matrix::Identity();
  if (viewBox.size() == 4) {
    if (viewBox[2] <= 0 || viewBox[3] <= 0) return nullptr;
    contentMatrix = ComputeViewBoxMatrix(viewBox, width, height, attribute("preserveAspectRatio"));
  } else {
    contentMatrix =
        Matrix::Scale(objectContent ? bounds.width : 1, objectContent ? bounds.height : 1);
  }

  // The mask retains the original fill-rule or the full stroke geometry, including caps, joins
  // and calibrated dashes. Its opacity is one; paint opacity belongs on the composited tiles.
  auto mask = _document->makeNode<Layer>();
  mask->id = generateUniqueId("patternClip");
  mask->visible = false;
  mask->includeInLayout = false;
  auto maskStyle = style;
  maskStyle.fill = stroke ? "none" : "white";
  maskStyle.stroke = stroke ? "white" : "none";
  convertChildren(element, mask->contents, maskStyle);
  auto coverage = geometryPath(element);
  bool hasPainter = false;
  for (auto item : mask->contents) {
    if (item->nodeType() == NodeType::Fill) {
      auto painter = static_cast<Fill*>(item);
      painter->id.clear();
      painter->alpha = 1;
      hasPainter = true;
    } else if (item->nodeType() == NodeType::Stroke) {
      auto painter = static_cast<Stroke*>(item);
      painter->id.clear();
      painter->alpha = 1;
      tgfx::Stroke outline(painter->width, ToTGFX(painter->cap), ToTGFX(painter->join),
                           painter->miterLimit);
      outline.applyToPath(&coverage);
      hasPainter = true;
    }
  }
  if (!hasPainter || coverage.isEmpty()) return nullptr;
  tgfx::Matrix inverse;
  if (!ToTGFX(tileMatrix).invert(&inverse)) return nullptr;
  auto area = inverse.mapRect(coverage.computeTightBounds());
  double firstX = std::floor((static_cast<double>(area.left) - x) / width);
  double firstY = std::floor((static_cast<double>(area.top) - y) / height);
  double columns = std::ceil((static_cast<double>(area.right) - x) / width) - firstX;
  double rows = std::ceil((static_cast<double>(area.bottom) - y) / height) - firstY;
  if (!std::isfinite(firstX) || !std::isfinite(firstY) || !std::isfinite(columns * rows) ||
      columns < 0 || rows < 0 || columns * rows > MaxTiles - _patternTileCount) {
    _document->errors.push_back("svg: pattern tile expansion limit exceeded");
    return nullptr;
  }
  _patternTileCount += static_cast<size_t>(columns * rows);
  auto result = _document->makeNode<Layer>();
  auto tiles = _document->makeNode<Layer>();
  tiles->mask = mask;
  tiles->maskType = MaskType::Alpha;
  const auto& opacity = stroke ? style.strokeOpacity : style.fillOpacity;
  tiles->alpha = opacity.empty() ? 1 : parseLength(opacity, 1);
  result->children = {mask, tiles};
  SVGValueScope<float> widthScope(_viewBoxWidth);
  SVGValueScope<float> heightScope(_viewBoxHeight);
  _viewBoxWidth = viewBox.size() == 4 ? viewBox[2] : objectContent ? 1 : viewportWidth;
  _viewBoxHeight = viewBox.size() == 4 ? viewBox[3] : objectContent ? 1 : viewportHeight;
  _effectStack.insert(pattern.get());
  auto patternStyle = definitionStyle(content);
  if (getAttribute(pattern, "overflow") == "visible") {
    // SVG 2 leaves overflow outside pattern tiles undefined. Use deterministic clipped tiles
    // instead of an unbounded expansion, and surface the limitation to the importer caller.
    _document->errors.push_back("svg: visible pattern overflow is clipped to the tile viewport");
  }
  for (size_t row = 0; row < static_cast<size_t>(rows); ++row) {
    for (size_t column = 0; column < static_cast<size_t>(columns); ++column) {
      if (_document->nodes.size() > 200000) {
        _document->errors.push_back("svg: pattern node expansion limit exceeded");
        _effectStack.erase(pattern.get());
        _patternTileCount = MaxTiles;
        return nullptr;
      }
      auto tile = _document->makeNode<Layer>();
      tile->matrix =
          tileMatrix * Matrix::Translate(static_cast<float>(x + (firstX + column) * width),
                                         static_cast<float>(y + (firstY + row) * height));
      tile->width = width;
      tile->height = height;
      tile->hasScrollRect = true;
      tile->scrollRect = Rect::MakeXYWH(0, 0, width, height);
      auto tileContent = _document->makeNode<Layer>();
      tileContent->matrix = contentMatrix;
      SVGValueScope<Matrix> contextScope(_contextPaintTransform);
      _contextPaintTransform = _contextPaintTransform * tile->matrix * contentMatrix;
      for (auto child = content->getFirstChild(); child; child = child->getNextSibling()) {
        auto converted = convertToLayer(child, patternStyle, depth + 1);
        if (converted) tileContent->children.push_back(converted);
      }
      tile->children.push_back(tileContent);
      tiles->children.push_back(tile);
    }
  }
  _effectStack.erase(pattern.get());
  return result;
}

InheritedStyle SVGParserContext::definitionStyle(const std::shared_ptr<DOMNode>& element,
                                                 int depth) {
  if (depth >= MAX_SVG_RECURSION_DEPTH) return {};
  auto parent = _parents.find(element.get());
  auto inherited =
      parent == _parents.end() ? InheritedStyle{} : definitionStyle(parent->second, depth + 1);
  return computeInheritedStyle(element, inherited);
}

// An origin-aligned rectangular clip can use a scrollRect without shifting the content.
Rect SVGParserContext::getOriginClipRect(const std::shared_ptr<DOMNode>& clip) {
  auto shape = clip->getFirstChild();
  if (!shape || shape->name != "rect" || shape->getNextSibling() || shape->getFirstChild() ||
      getAttribute(clip, "clipPathUnits", "userSpaceOnUse") != "userSpaceOnUse") {
    return {};
  }
  for (const auto& node : {clip, shape}) {
    if (!getAttribute(node, "transform").empty() ||
        getAttribute(node, "clip-path", "none") != "none" ||
        getAttribute(node, "display") == "none" || getAttribute(node, "visibility") == "hidden" ||
        _smilAnimations.count(node.get())) {
      return {};
    }
  }
  tgfx::Rect bounds = {};
  if (!geometryPath(shape).isRect(&bounds) || bounds.left != 0 || bounds.top != 0) return {};
  return FromTGFX(bounds);
}

Layer* SVGParserContext::applyMaskReferences(Layer* layer, const std::shared_ptr<DOMNode>& element,
                                             int depth) {
  // Filter the source first, then clip, then mask, and finally apply group opacity. Each effect
  // instance and its owner share a parent coordinate system, including singular/reflected CTMs.
  // A definition is a template: sharing its Layer would give it multiple owners in tgfx.
  for (const char* property : {"clip-path", "mask"}) {
    if (_convertingClipPath && std::strcmp(property, "mask") == 0) continue;
    auto ref = _defs.find(resolveUrl(getAttribute(element, property)));
    if (ref == _defs.end()) continue;
    bool isClip = std::strcmp(property, "clip-path") == 0;
    if (ref->second->name != (isClip ? "clipPath" : "mask")) continue;
    if (_effectStack.count(ref->second.get()) || depth >= MAX_SVG_RECURSION_DEPTH) {
      _document->errors.push_back("svg: cyclic or excessively nested " + std::string(property));
      layer->visible = false;
      continue;
    }
    if (isClip && !layer->hasScrollRect && layer->filters.empty() && layer->styles.empty()) {
      const auto rect = getOriginClipRect(ref->second);
      if (!rect.isEmpty()) {
        layer->hasScrollRect = true;
        layer->scrollRect = rect;
        if (std::isnan(layer->width)) layer->width = rect.width;
        if (std::isnan(layer->height)) layer->height = rect.height;
        continue;
      }
    }
    auto mask = convertMaskElement(ref->second, getShapeBounds(element), depth + 1);
    auto wrapper = _document->makeNode<Layer>();
    wrapper->id = std::move(layer->id);
    wrapper->matrix = layer->matrix;
    wrapper->alpha = layer->alpha;
    wrapper->blendMode = layer->blendMode;
    layer->matrix = Matrix::Identity();
    layer->alpha = 1;
    layer->blendMode = BlendMode::Normal;
    layer->mask = mask;
    layer->maskType = isClip || getAttribute(ref->second, "mask-type") == "alpha"
                          ? MaskType::Alpha
                          : MaskType::Luminance;
    wrapper->children = {mask, layer};
    layer = wrapper;
  }
  return layer;
}

Layer* SVGParserContext::convertMaskElement(const std::shared_ptr<DOMNode>& maskElement,
                                            const Rect& bounds, int depth) {
  bool isClip = maskElement->name == "clipPath";
  auto maskLayer = _document->makeNode<Layer>();
  maskLayer->id = generateUniqueId(isClip ? "clip" : "mask");
  maskLayer->name = getAttribute(maskElement, "id");
  // The mask and owner share a dedicated parent. The reference prevents the mask from
  // painting on its own, and consumers can use its visible flag to enable masking.
  maskLayer->includeInLayout = false;
  bool objectContent = getAttribute(maskElement, isClip ? "clipPathUnits" : "maskContentUnits",
                                    "userSpaceOnUse") == "objectBoundingBox";
  auto content = _document->makeNode<Layer>();
  if (objectContent) {
    if (bounds.isEmpty()) return maskLayer;
    content->matrix =
        Matrix::Translate(bounds.x, bounds.y) * Matrix::Scale(bounds.width, bounds.height);
  }
  content->matrix =
      content->matrix * MatrixFromSVGTransform(getAttribute(maskElement, "transform"));
  Layer* contentParent = maskLayer;
  if (!isClip) {
    bool objectRegion =
        getAttribute(maskElement, "maskUnits", "objectBoundingBox") == "objectBoundingBox";
    float unitW = objectRegion ? 1 : _viewBoxWidth;
    float unitH = objectRegion ? 1 : _viewBoxHeight;
    float x = parseLength(getAttribute(maskElement, "x", "-10%"), unitW);
    float y = parseLength(getAttribute(maskElement, "y", "-10%"), unitH);
    float width = parseLength(getAttribute(maskElement, "width", "120%"), unitW);
    float height = parseLength(getAttribute(maskElement, "height", "120%"), unitH);
    if (objectRegion) {
      x = bounds.x + x * bounds.width;
      y = bounds.y + y * bounds.height;
      width *= bounds.width;
      height *= bounds.height;
    }
    if (width <= 0 || height <= 0) return maskLayer;
    // scrollRect changes the local origin as well as clipping. Use a zero-origin viewport
    // translated to the mask region, and counter-translate its content.
    // tgfx draws a mask root directly, bypassing drawChild's scroll-rect clip. Keep the region
    // on a child, with an explicit rect because the mask subtree is excluded from layout.
    contentParent = _document->makeNode<Layer>();
    contentParent->matrix = Matrix::Translate(x, y);
    contentParent->width = width;
    contentParent->height = height;
    contentParent->hasScrollRect = true;
    contentParent->scrollRect = Rect::MakeXYWH(0, 0, width, height);
    maskLayer->children.push_back(contentParent);
    content->matrix = Matrix::Translate(-x, -y) * content->matrix;
  }
  float savedWidth = _viewBoxWidth;
  float savedHeight = _viewBoxHeight;
  bool savedClip = _convertingClipPath;
  if (objectContent) _viewBoxWidth = _viewBoxHeight = 1;
  _convertingClipPath = isClip;
  _effectStack.insert(maskElement.get());
  auto style = definitionStyle(maskElement);
  for (auto child = maskElement->getFirstChild(); child; child = child->getNextSibling()) {
    auto converted = convertToLayer(child, style, depth + 1);
    if (converted != nullptr) content->children.push_back(converted);
  }
  _effectStack.erase(maskElement.get());
  _viewBoxWidth = savedWidth;
  _viewBoxHeight = savedHeight;
  _convertingClipPath = savedClip;
  contentParent->children.push_back(content);
  return maskLayer;
}
bool SVGParserContext::convertFilterElement(const std::shared_ptr<DOMNode>& filterElement,
                                            std::vector<LayerFilter*>& filters,
                                            std::vector<LayerStyle*>& styles,
                                            ShadowOnlyType* outShadowOnlyType) {
  SVGFilterParser parser(this);
  return parser.parse(filterElement, filters, styles, outShadowOnlyType);
}

void SVGParserContext::addFillStroke(const std::shared_ptr<DOMNode>& element,
                                     std::vector<Element*>& contents,
                                     const InheritedStyle& inheritedStyle, bool includeFill) {
  if (_convertingClipPath) {
    auto fill = _document->makeNode<Fill>();
    auto color = _document->makeNode<SolidColor>();
    color->color = {1, 1, 1, 1};
    fill->color = color;
    fill->fillRule = inheritedStyle.clipRule == "evenodd" ? FillRule::EvenOdd : FillRule::Winding;
    contents.push_back(fill);
    return;
  }
  // Lazily compute shape bounds only when needed (for gradient/pattern references).
  bool boundsComputed = false;
  Rect shapeBounds = {};

  // Use the resolved paint so pattern masks can override the element's authored fill.
  std::string fill = inheritedStyle.fill;
  bool contextFill = fill == "context-fill" || fill == "context-stroke";
  if (fill == "context-fill") fill = _contextFill;
  if (fill == "context-stroke") fill = _contextStroke;

  // Determine the effective fill-rule once so it applies to every fill branch below. Inside a
  // <clipPath> the winding rule is carried by `clip-rule` rather than `fill-rule`, and a clip
  // child usually has no `fill` attribute (taking the default-black branch), so honour either
  // spelling here to keep an even-odd clip's interior hole intact.
  std::string fillRule = getAttribute(element, "fill-rule");
  if (fillRule.empty()) {
    fillRule = getAttribute(element, "clip-rule");
  }
  if (fillRule.empty()) {
    fillRule = inheritedStyle.fillRule;
  }
  FillRule effectiveFillRule = (fillRule == "evenodd") ? FillRule::EvenOdd : FillRule::Winding;

  // A shape carrying a DOM `id` (assigned by the HTML importer for animated inline-SVG shapes) gets
  // deterministic painter ids so the pre-resolve animation objects can target its Fill / Stroke by
  // string. Empty when the shape has no id (the common static case), which leaves the node id blank.
  std::string elementId = getAttribute(element, "id");
  if ((!_effectStack.empty() || !_useStack.empty()) && !elementId.empty()) {
    elementId = generateUniqueId(elementId + "_");
  }
  std::string fillId = elementId.empty() ? std::string() : elementId + "__fill";
  std::string strokeId = elementId.empty() ? std::string() : elementId + "__stroke";

  // Only add fill if we have an effective fill value that is not "none".
  // If fill is empty and no inherited value, SVG default is black fill.
  // But if inherited value is "none", we skip fill entirely.
  if (includeFill && fill != "none") {
    if (fill.empty()) {
      // No fill specified anywhere - use SVG default black.
      auto fillNode = _document->makeNode<Fill>();
      fillNode->id = fillId;
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = {0, 0, 0, 1, ColorSpace::SRGB};
      fillNode->color = solidColor;
      fillNode->fillRule = effectiveFillRule;
      contents.push_back(fillNode);
    } else if (fill.compare(0, 4, "url(") == 0) {
      auto fillNode = _document->makeNode<Fill>();
      fillNode->id = fillId;
      std::string refId = resolveUrl(fill);
      // Use getColorSourceForRef which handles reference counting.
      if (!boundsComputed) {
        shapeBounds = getShapeBounds(element);
        boundsComputed = true;
      }
      fillNode->color = getColorSourceForRef(refId, shapeBounds, contextFill);
      // Apply fill-opacity even for url() fills.
      std::string fillOpacity = getAttribute(element, "fill-opacity");
      if (fillOpacity.empty()) {
        fillOpacity = inheritedStyle.fillOpacity;
      }
      if (!fillOpacity.empty()) {
        fillNode->alpha = strtof(fillOpacity.c_str(), nullptr);
      }
      fillNode->fillRule = effectiveFillRule;
      if (fillNode->color != nullptr) contents.push_back(fillNode);
    } else {
      auto fillNode = _document->makeNode<Fill>();
      fillNode->id = fillId;

      // Determine effective fill-opacity.
      std::string fillOpacity = getAttribute(element, "fill-opacity");
      if (fillOpacity.empty()) {
        fillOpacity = inheritedStyle.fillOpacity;
      }
      if (!fillOpacity.empty()) {
        fillNode->alpha = strtof(fillOpacity.c_str(), nullptr);
      }

      // Convert color to SolidColor for PAGX compatibility.
      // SolidColor is always inlined (no id).
      Color parsedColor = parseColor(fill);
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = parsedColor;
      fillNode->color = solidColor;
      fillNode->fillRule = effectiveFillRule;

      contents.push_back(fillNode);
    }
  }

  // Pattern masks and separate fill/stroke layers can override the resolved stroke.
  std::string stroke = inheritedStyle.stroke;
  bool contextStroke = stroke == "context-fill" || stroke == "context-stroke";
  if (stroke == "context-fill") stroke = _contextFill;
  if (stroke == "context-stroke") stroke = _contextStroke;

  if (!stroke.empty() && stroke != "none") {
    // Check stroke width first. A zero-width stroke is invisible and should be skipped.
    std::string strokeWidth = getAttribute(element, "stroke-width");
    if (strokeWidth.empty()) {
      strokeWidth = inheritedStyle.strokeWidth;
    }
    float parsedStrokeWidth = 1;
    if (!strokeWidth.empty()) {
      parsedStrokeWidth = parseLength(strokeWidth, _viewBoxWidth);
    }
    if (parsedStrokeWidth <= 0) {
      // Skip creating an invisible zero-width stroke.
      return;
    }

    auto strokeNode = _document->makeNode<Stroke>();
    strokeNode->id = strokeId;

    // Determine effective stroke-opacity. Applies to both url() and solid color strokes.
    std::string strokeOpacity = getAttribute(element, "stroke-opacity");
    if (strokeOpacity.empty()) {
      strokeOpacity = inheritedStyle.strokeOpacity;
    }
    if (!strokeOpacity.empty()) {
      strokeNode->alpha = strtof(strokeOpacity.c_str(), nullptr);
    }

    if (stroke.compare(0, 4, "url(") == 0) {
      std::string refId = resolveUrl(stroke);
      // Use getColorSourceForRef which handles reference counting.
      if (!boundsComputed) {
        shapeBounds = getShapeBounds(element);
        boundsComputed = true;
      }
      strokeNode->color = getColorSourceForRef(refId, shapeBounds, contextStroke);
    } else {
      // Convert color to SolidColor for PAGX compatibility.
      // SolidColor is always inlined (no id).
      Color parsedColor = parseColor(stroke);
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = parsedColor;
      strokeNode->color = solidColor;
    }

    strokeNode->width = parsedStrokeWidth;

    std::string strokeLinecap = getAttribute(element, "stroke-linecap");
    if (strokeLinecap.empty()) {
      strokeLinecap = inheritedStyle.strokeLinecap;
    }
    if (!strokeLinecap.empty()) {
      strokeNode->cap = LineCapFromString(strokeLinecap);
    }

    std::string strokeLinejoin = getAttribute(element, "stroke-linejoin");
    if (strokeLinejoin.empty()) {
      strokeLinejoin = inheritedStyle.strokeLinejoin;
    }
    if (!strokeLinejoin.empty()) {
      strokeNode->join = LineJoinFromString(strokeLinejoin);
    }

    std::string strokeMiterlimit = getAttribute(element, "stroke-miterlimit");
    if (strokeMiterlimit.empty()) {
      strokeMiterlimit = inheritedStyle.strokeMiterlimit;
    }
    if (!strokeMiterlimit.empty()) {
      strokeNode->miterLimit = strtof(strokeMiterlimit.c_str(), nullptr);
    }

    std::string dashArray = getAttribute(element, "stroke-dasharray");
    if (dashArray.empty()) {
      dashArray = inheritedStyle.strokeDasharray;
    }
    if (!dashArray.empty() && dashArray != "none") {
      // Parse dash array values, which may contain units (e.g., "2px,2px" or "2,2").
      // Use parseLength to handle both numeric values and values with units.
      std::string token;
      for (size_t i = 0; i <= dashArray.size(); i++) {
        char c = (i < dashArray.size()) ? dashArray[i] : ',';
        if (c == ',' || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
          if (!token.empty()) {
            strokeNode->dashes.push_back(parseLength(token, _viewBoxWidth));
            token.clear();
          }
        } else {
          token += c;
        }
      }
    }

    std::string dashOffset = getAttribute(element, "stroke-dashoffset");
    if (dashOffset.empty()) {
      dashOffset = inheritedStyle.strokeDashoffset;
    }
    if (!dashOffset.empty()) {
      strokeNode->dashOffset = parseLength(dashOffset, _viewBoxWidth);
    }

    // SVG `pathLength` lets the author normalise the path to a chosen total length, so
    // `stroke-dasharray` / `stroke-dashoffset` values are expressed in that normalised space
    // (e.g. HTMLExporter emits `pathLength="1"` with fractional dashes to encode a trim path).
    // Scale the dash values back into user units by the real-to-author length ratio; without
    // this the fractional dashes are treated as absolute pixels and collapse into a solid line.
    std::string pathLengthStr = getAttribute(element, "pathLength");
    if (!strokeNode->dashes.empty() && !pathLengthStr.empty()) {
      float authorLength = strtof(pathLengthStr.c_str(), nullptr);
      if (authorLength > 0.0f) {
        float realLength = computePathTotalLength(element);
        if (realLength > 0.0f) {
          float scale = realLength / authorLength;
          for (auto& dash : strokeNode->dashes) {
            dash *= scale;
          }
          strokeNode->dashOffset *= scale;
        }
      }
    }

    // SVG <circle>/<ellipse> path starts at 3 o'clock (cx+r, cy) and proceeds
    // clockwise. PAGX <Ellipse> path starts at 12 o'clock, also clockwise. The
    // 90-degree phase difference would offset every dash by perimeter/4 if left
    // untouched, breaking donut charts that rely on stroke-dasharray. We shift
    // the dash phase by perimeter/4 so the first dash anchors at 3 o'clock,
    // matching SVG. Pixel tests on the renderer show that tgfx's dashOffset
    // shifts the phase along the reverse path direction, so a negative value
    // is required to advance the start point clockwise.
    //
    // Skip this correction when stroke-dashoffset is animated: the animation's
    // keyframe values come from the SVG author's coordinate space (un-corrected),
    // and applying the phase shift only to the static base value would cause a
    // visual jump when the animation starts.
    bool dashOffsetAnimated = false;
    auto smilIt = _smilAnimations.find(element.get());
    if (smilIt != _smilAnimations.end()) {
      for (const auto& animEl : smilIt->second.animates) {
        if (getAttribute(animEl, "attributeName") == "stroke-dashoffset") {
          dashOffsetAnimated = true;
          break;
        }
      }
    }
    if (!dashOffsetAnimated && !strokeNode->dashes.empty() &&
        (element->name == "circle" || element->name == "ellipse")) {
      float rx = 0.0f;
      float ry = 0.0f;
      if (element->name == "circle") {
        rx = ry = parseLength(getAttribute(element, "r"), _viewBoxWidth);
      } else {
        rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
        ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
      }
      const float sum = rx + ry;
      if (sum > 0.0f) {
        // Ramanujan's first approximation; exact when rx == ry.
        const float h = (rx - ry) * (rx - ry) / (sum * sum);
        const float perimeter = static_cast<float>(M_PI) * sum *
                                (1.0f + 3.0f * h / (10.0f + std::sqrt(4.0f - 3.0f * h)));
        strokeNode->dashOffset -= perimeter / 4.0f;
      }
    }

    if (strokeNode->color != nullptr) contents.push_back(strokeNode);
  }
}
// Text box estimation for objectBoundingBox paints: no font metrics are available at import time,
// so a glyph contributes about one em when it is full-width (CJK) and 0.6 em otherwise. Only the
// gradient reference geometry depends on this — the text layout itself still uses the real font.
constexpr float kFullWidthAdvanceEm = 1.0f;
constexpr float kProportionalAdvanceEm = 0.6f;

// Decodes one UTF-8 sequence and returns its advance in em. Counting code points instead of bytes
// keeps a CJK string from being sized three times too wide.
static float Utf8AdvanceEm(const std::string& text, size_t* index) {
  const auto lead = static_cast<unsigned char>(text[*index]);
  uint32_t code = lead;
  size_t length = 1;
  if ((lead & 0xE0) == 0xC0) {
    length = 2;
    code = lead & 0x1Fu;
  } else if ((lead & 0xF0) == 0xE0) {
    length = 3;
    code = lead & 0x0Fu;
  } else if ((lead & 0xF8) == 0xF0) {
    length = 4;
    code = lead & 0x07u;
  }
  if (*index + length > text.size()) {
    length = 1;
  }
  for (size_t i = 1; i < length; ++i) {
    code = (code << 6) | (static_cast<unsigned char>(text[(*index) + i]) & 0x3Fu);
  }
  *index += length;
  // CJK Unified Ideographs, Hiragana / Katakana, Hangul and full-width forms start at U+2E80.
  return code >= 0x2E80u ? kFullWidthAdvanceEm : kProportionalAdvanceEm;
}

static float CollectTextAdvanceEm(const std::shared_ptr<DOMNode>& node) {
  if (node == nullptr) {
    return 0.0f;
  }
  float advance = 0.0f;
  auto child = node->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Text) {
      const auto& text = child->name;
      for (size_t index = 0; index < text.size();) {
        advance += Utf8AdvanceEm(text, &index);
      }
    } else {
      advance += CollectTextAdvanceEm(child);
    }
    child = child->getNextSibling();
  }
  return advance;
}

Rect SVGParserContext::getShapeBounds(const std::shared_ptr<DOMNode>& element) {
  // Text has no geometry branch of its own: without an estimate the box stays empty and an
  // objectBoundingBox gradient or pattern collapses onto a single point.
  if (element->name == "text") {
    float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
    const float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
    std::string fontSizeStr = getAttribute(element, "font-size");
    const float fontSize =
        fontSizeStr.empty() ? DEFAULT_FONT_SIZE : parseLength(fontSizeStr, _viewBoxHeight);
    const float width = CollectTextAdvanceEm(element) * fontSize;
    // The anchor decides which side of `x` the glyphs run to; without this a centred or end-anchored
    // run would shift an objectBoundingBox paint by up to a full width.
    const auto anchor = getAttribute(element, "text-anchor");
    if (anchor == "middle") {
      x -= width * 0.5f;
    } else if (anchor == "end") {
      x -= width;
    }
    // The baseline sits at `y`: the box reaches one line above it and a descender below.
    return Rect::MakeXYWH(x, y - fontSize, width, fontSize * 1.2f);
  }

  // SVG objectBoundingBox excludes stroke, filters and clipping. Evaluate curve extrema in the
  // owner's local coordinates; PathData::getBounds() intentionally remains a control-point box.
  return FromTGFX(geometryPath(element).computeTightBounds());
}
tgfx::Path SVGParserContext::geometryPath(const std::shared_ptr<DOMNode>& element, int depth) {
  const auto& tag = element->name;
  tgfx::Path path = {};
  if (depth >= MAX_SVG_RECURSION_DEPTH || getAttribute(element, "display") == "none") return path;
  if (tag == "g" || tag == "symbol" || tag == "svg") {
    for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
      auto childPath = geometryPath(child, depth + 1);
      childPath.transform(ToTGFX(MatrixFromSVGTransform(getAttribute(child, "transform"))));
      path.addPath(childPath);
    }
  } else if (tag == "use") {
    auto refId = resolveUrl(getHrefAttribute(element));
    auto ref = _elementsById.find(refId);
    if (ref != _elementsById.end() && _useStack.count(refId) == 0) {
      _useStack.insert(refId);
      auto matrix = Matrix::Translate(parseLength(getAttribute(element, "x"), _viewBoxWidth),
                                      parseLength(getAttribute(element, "y"), _viewBoxHeight));
      auto viewBox = parseViewBox(getAttribute(ref->second, "viewBox"));
      if ((ref->second->name == "symbol" || ref->second->name == "svg") && viewBox.size() == 4 &&
          viewBox[2] > 0 && viewBox[3] > 0) {
        auto width =
            parseLength(getAttribute(element, "width", getAttribute(ref->second, "width", "100%")),
                        _viewBoxWidth);
        auto height = parseLength(
            getAttribute(element, "height", getAttribute(ref->second, "height", "100%")),
            _viewBoxHeight);
        matrix = matrix * ComputeViewBoxMatrix(viewBox, width, height,
                                               getAttribute(ref->second, "preserveAspectRatio"));
      }
      path = geometryPath(ref->second, depth + 1);
      matrix = matrix * MatrixFromSVGTransform(getAttribute(ref->second, "transform"));
      path.transform(ToTGFX(matrix));
      _useStack.erase(refId);
    }
  } else if (tag == "path") {
    std::string d = getAttribute(element, "d");
    if (!d.empty()) {
      path = ToTGFX(PathDataFromSVGString(d));
    }
  } else if (tag == "polyline" || tag == "polygon") {
    std::string pointsStr = getAttribute(element, "points");
    if (!pointsStr.empty()) {
      path = ToTGFX(parsePoints(pointsStr, tag == "polygon"));
    }
  } else if (tag == "line") {
    float x1 = parseLength(getAttribute(element, "x1"), _viewBoxWidth);
    float y1 = parseLength(getAttribute(element, "y1"), _viewBoxHeight);
    float x2 = parseLength(getAttribute(element, "x2"), _viewBoxWidth);
    float y2 = parseLength(getAttribute(element, "y2"), _viewBoxHeight);
    path.moveTo(x1, y1);
    path.lineTo(x2, y2);
  } else if (tag == "circle") {
    float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
    float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
    float r = parseLength(getAttribute(element, "r"), _viewBoxWidth);
    path.addOval(tgfx::Rect::MakeXYWH(cx - r, cy - r, r * 2, r * 2));
  } else if (tag == "ellipse") {
    float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
    float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
    float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
    float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
    path.addOval(tgfx::Rect::MakeXYWH(cx - rx, cy - ry, rx * 2, ry * 2));
  } else if (tag == "rect") {
    float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
    float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
    float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
    float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
    float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
    float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
    if (rx == 0) {
      rx = ry;
    }
    if (ry == 0) {
      ry = rx;
    }
    path.addRoundRect(tgfx::Rect::MakeXYWH(x, y, width, height), rx, ry);
  }
  return path;
}

float SVGParserContext::computePathTotalLength(const std::shared_ptr<DOMNode>& element) {
  auto path = geometryPath(element);
  if (path.isEmpty()) {
    return 0.0f;
  }
  auto measure = tgfx::PathMeasure::MakeFrom(path);
  if (measure == nullptr) {
    return 0.0f;
  }
  float total = 0.0f;
  do {
    total += measure->getLength();
  } while (measure->nextContour());
  return total;
}
InheritedStyle SVGParserContext::computeInheritedStyle(const std::shared_ptr<DOMNode>& element,
                                                       const InheritedStyle& parentStyle) {
  InheritedStyle style = parentStyle;
  auto marker = getAttribute(element, "marker");
  if (!marker.empty() && marker != "inherit" && marker != "unset") {
    style.markerStart = style.markerMid = style.markerEnd = marker;
  }

  static const std::pair<const char*, std::string InheritedStyle::*> StyleProperties[] = {
      {"color", &InheritedStyle::color},
      {"fill", &InheritedStyle::fill},
      {"stroke", &InheritedStyle::stroke},
      {"fill-opacity", &InheritedStyle::fillOpacity},
      {"stroke-opacity", &InheritedStyle::strokeOpacity},
      {"fill-rule", &InheritedStyle::fillRule},
      {"clip-rule", &InheritedStyle::clipRule},
      {"marker-start", &InheritedStyle::markerStart},
      {"marker-mid", &InheritedStyle::markerMid},
      {"marker-end", &InheritedStyle::markerEnd},
      {"stroke-dasharray", &InheritedStyle::strokeDasharray},
      {"stroke-dashoffset", &InheritedStyle::strokeDashoffset},
      {"stroke-width", &InheritedStyle::strokeWidth},
      {"stroke-linecap", &InheritedStyle::strokeLinecap},
      {"stroke-linejoin", &InheritedStyle::strokeLinejoin},
      {"stroke-miterlimit", &InheritedStyle::strokeMiterlimit},
      {"font-family", &InheritedStyle::fontFamily},
      {"font-size", &InheritedStyle::fontSize},
      {"font-weight", &InheritedStyle::fontWeight},
      {"font-style", &InheritedStyle::fontStyle},
      {"font-stretch", &InheritedStyle::fontStretch},
      {"letter-spacing", &InheritedStyle::letterSpacing},
      {"text-anchor", &InheritedStyle::textAnchor},
  };

  for (const auto& [propName, memberPtr] : StyleProperties) {
    auto value = getAttribute(element, propName);
    if (!value.empty()) {
      style.*memberPtr = value;
    }
  }

  return style;
}

// Parse CSS Color Level 4 color() function: color(display-p3 r g b) or color(display-p3 r g b / a).
// Returns a Color with alpha=-1 on parse failure.
static Color ParseCSSColorFunction(const std::string& value) {
  auto start = value.find('(');
  auto end = value.find(')');
  if (start == std::string::npos || end == std::string::npos) {
    return {0, 0, 0, -1};
  }
  auto inner = value.substr(start + 1, end - start - 1);
  // Trim leading whitespace.
  inner.erase(0, inner.find_first_not_of(" \t"));

  // Detect color space identifier.
  ColorSpace colorSpace = ColorSpace::SRGB;
  if (inner.compare(0, 10, "display-p3") == 0) {
    colorSpace = ColorSpace::DisplayP3;
    inner = inner.substr(10);
  } else if (inner.compare(0, 7, "a98-rgb") == 0) {
    inner = inner.substr(7);
  } else if (inner.compare(0, 7, "rec2020") == 0) {
    inner = inner.substr(7);
  } else if (inner.compare(0, 4, "srgb") == 0) {
    inner = inner.substr(4);
  }

  // Trim whitespace after color space name.
  inner.erase(0, inner.find_first_not_of(" \t"));
  auto lastNonSpace = inner.find_last_not_of(" \t");
  if (lastNonSpace != std::string::npos) {
    inner.erase(lastNonSpace + 1);
  } else {
    inner.clear();
  }

  // Parse space-separated values and optional "/ alpha".
  std::vector<float> components;
  float alpha = 1.0f;
  const char* ptr = inner.c_str();
  const char* endPtr = ptr + inner.size();
  bool foundSlash = false;
  while (ptr < endPtr) {
    while (ptr < endPtr && std::isspace(*ptr)) {
      ++ptr;
    }
    if (ptr >= endPtr) {
      break;
    }
    if (*ptr == '/') {
      foundSlash = true;
      ++ptr;
      continue;
    }
    char* numEnd = nullptr;
    float val = strtof(ptr, &numEnd);
    if (numEnd == ptr) {
      break;
    }
    if (foundSlash) {
      alpha = val;
    } else {
      components.push_back(val);
    }
    ptr = numEnd;
  }
  if (components.size() >= 3) {
    return {components[0], components[1], components[2], alpha, colorSpace};
  }
  return {0, 0, 0, -1};
}
Color SVGParserContext::parseColor(const std::string& value) {
  if (value.empty() || value == "none") {
    return {0, 0, 0, 0, ColorSpace::SRGB};
  }

  if (value[0] == '#') {
    uint32_t hex = 0;
    Color color = {};
    color.colorSpace = ColorSpace::SRGB;
    if (value.length() == 4) {
      // #RGB -> #RRGGBB
      char r = value[1];
      char g = value[2];
      char b = value[3];
      char expanded[7] = {r, r, g, g, b, b, '\0'};
      hex = strtoul(expanded, nullptr, 16);
      color.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
      color.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
      color.blue = static_cast<float>(hex & 0xFF) / 255.0f;
      color.alpha = 1.0f;
      return color;
    } else if (value.length() == 7) {
      hex = strtoul(value.c_str() + 1, nullptr, 16);
      color.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
      color.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
      color.blue = static_cast<float>(hex & 0xFF) / 255.0f;
      color.alpha = 1.0f;
      return color;
    } else if (value.length() == 9) {
      hex = strtoul(value.c_str() + 1, nullptr, 16);
      color.red = static_cast<float>((hex >> 24) & 0xFF) / 255.0f;
      color.green = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
      color.blue = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
      color.alpha = static_cast<float>(hex & 0xFF) / 255.0f;
      return color;
    }
  }

  if (value.compare(0, 3, "rgb") == 0) {
    size_t start = value.find('(');
    size_t end = value.find(')');
    if (start != std::string::npos && end != std::string::npos) {
      std::string inner = value.substr(start + 1, end - start - 1);
      auto components = ParseFloatList(inner);
      float r = 0, g = 0, b = 0, a = 1.0f;
      if (components.size() >= 3) {
        r = components[0];
        g = components[1];
        b = components[2];
        if (components.size() >= 4) {
          a = components[3];
        }
      }
      return {r / 255.0f, g / 255.0f, b / 255.0f, a, ColorSpace::SRGB};
    }
  }

  // CSS Color 3/4 hsl()/hsla(). SVG presentation attributes (`fill="hsl(120,100%,50%)"`,
  // `stroke="hsla(...)"`) preserve the authored function call verbatim, so the importer must
  // resolve the same colour space the browser does. Falls through to the named-color table on
  // a parse miss to preserve the historical behaviour for malformed input.
  if (value.size() >= 3 && (value[0] == 'h' || value[0] == 'H') &&
      (value[1] == 's' || value[1] == 'S') && (value[2] == 'l' || value[2] == 'L')) {
    Color hsl = {};
    if (ParseCSSHSLColor(value, hsl)) {
      return hsl;
    }
  }

  // CSS Color Level 4: color(display-p3 r g b) or color(display-p3 r g b / a)
  if (value.compare(0, 6, "color(") == 0) {
    auto color = ParseCSSColorFunction(value);
    if (color.alpha >= 0) {
      return color;
    }
  }

  // SVG/CSS named colors (CSS Color 3 + CSS Color 4 rebeccapurple).
  // clang-format off
  static const std::unordered_map<std::string, uint32_t> namedColors = {
      {"aliceblue", 0xF0F8FF},
      {"antiquewhite", 0xFAEBD7},
      {"aqua", 0x00FFFF},
      {"aquamarine", 0x7FFFD4},
      {"azure", 0xF0FFFF},
      {"beige", 0xF5F5DC},
      {"bisque", 0xFFE4C4},
      {"black", 0x000000},
      {"blanchedalmond", 0xFFEBCD},
      {"blue", 0x0000FF},
      {"blueviolet", 0x8A2BE2},
      {"brown", 0xA52A2A},
      {"burlywood", 0xDEB887},
      {"cadetblue", 0x5F9EA0},
      {"chartreuse", 0x7FFF00},
      {"chocolate", 0xD2691E},
      {"coral", 0xFF7F50},
      {"cornflowerblue", 0x6495ED},
      {"cornsilk", 0xFFF8DC},
      {"crimson", 0xDC143C},
      {"cyan", 0x00FFFF},
      {"darkblue", 0x00008B},
      {"darkcyan", 0x008B8B},
      {"darkgoldenrod", 0xB8860B},
      {"darkgray", 0xA9A9A9},
      {"darkgreen", 0x006400},
      {"darkgrey", 0xA9A9A9},
      {"darkkhaki", 0xBDB76B},
      {"darkmagenta", 0x8B008B},
      {"darkolivegreen", 0x556B2F},
      {"darkorange", 0xFF8C00},
      {"darkorchid", 0x9932CC},
      {"darkred", 0x8B0000},
      {"darksalmon", 0xE9967A},
      {"darkseagreen", 0x8FBC8F},
      {"darkslateblue", 0x483D8B},
      {"darkslategray", 0x2F4F4F},
      {"darkslategrey", 0x2F4F4F},
      {"darkturquoise", 0x00CED1},
      {"darkviolet", 0x9400D3},
      {"deeppink", 0xFF1493},
      {"deepskyblue", 0x00BFFF},
      {"dimgray", 0x696969},
      {"dimgrey", 0x696969},
      {"dodgerblue", 0x1E90FF},
      {"firebrick", 0xB22222},
      {"floralwhite", 0xFFFAF0},
      {"forestgreen", 0x228B22},
      {"fuchsia", 0xFF00FF},
      {"gainsboro", 0xDCDCDC},
      {"ghostwhite", 0xF8F8FF},
      {"gold", 0xFFD700},
      {"goldenrod", 0xDAA520},
      {"gray", 0x808080},
      {"green", 0x008000},
      {"greenyellow", 0xADFF2F},
      {"grey", 0x808080},
      {"honeydew", 0xF0FFF0},
      {"hotpink", 0xFF69B4},
      {"indianred", 0xCD5C5C},
      {"indigo", 0x4B0082},
      {"ivory", 0xFFFFF0},
      {"khaki", 0xF0E68C},
      {"lavender", 0xE6E6FA},
      {"lavenderblush", 0xFFF0F5},
      {"lawngreen", 0x7CFC00},
      {"lemonchiffon", 0xFFFACD},
      {"lightblue", 0xADD8E6},
      {"lightcoral", 0xF08080},
      {"lightcyan", 0xE0FFFF},
      {"lightgoldenrodyellow", 0xFAFAD2},
      {"lightgray", 0xD3D3D3},
      {"lightgreen", 0x90EE90},
      {"lightgrey", 0xD3D3D3},
      {"lightpink", 0xFFB6C1},
      {"lightsalmon", 0xFFA07A},
      {"lightseagreen", 0x20B2AA},
      {"lightskyblue", 0x87CEFA},
      {"lightslategray", 0x778899},
      {"lightslategrey", 0x778899},
      {"lightsteelblue", 0xB0C4DE},
      {"lightyellow", 0xFFFFE0},
      {"lime", 0x00FF00},
      {"limegreen", 0x32CD32},
      {"linen", 0xFAF0E6},
      {"magenta", 0xFF00FF},
      {"maroon", 0x800000},
      {"mediumaquamarine", 0x66CDAA},
      {"mediumblue", 0x0000CD},
      {"mediumorchid", 0xBA55D3},
      {"mediumpurple", 0x9370DB},
      {"mediumseagreen", 0x3CB371},
      {"mediumslateblue", 0x7B68EE},
      {"mediumspringgreen", 0x00FA9A},
      {"mediumturquoise", 0x48D1CC},
      {"mediumvioletred", 0xC71585},
      {"midnightblue", 0x191970},
      {"mintcream", 0xF5FFFA},
      {"mistyrose", 0xFFE4E1},
      {"moccasin", 0xFFE4B5},
      {"navajowhite", 0xFFDEAD},
      {"navy", 0x000080},
      {"oldlace", 0xFDF5E6},
      {"olive", 0x808000},
      {"olivedrab", 0x6B8E23},
      {"orange", 0xFFA500},
      {"orangered", 0xFF4500},
      {"orchid", 0xDA70D6},
      {"palegoldenrod", 0xEEE8AA},
      {"palegreen", 0x98FB98},
      {"paleturquoise", 0xAFEEEE},
      {"palevioletred", 0xDB7093},
      {"papayawhip", 0xFFEFD5},
      {"peachpuff", 0xFFDAB9},
      {"peru", 0xCD853F},
      {"pink", 0xFFC0CB},
      {"plum", 0xDDA0DD},
      {"powderblue", 0xB0E0E6},
      {"purple", 0x800080},
      {"red", 0xFF0000},
      {"rosybrown", 0xBC8F8F},
      {"royalblue", 0x4169E1},
      {"saddlebrown", 0x8B4513},
      {"salmon", 0xFA8072},
      {"sandybrown", 0xF4A460},
      {"seagreen", 0x2E8B57},
      {"seashell", 0xFFF5EE},
      {"sienna", 0xA0522D},
      {"silver", 0xC0C0C0},
      {"skyblue", 0x87CEEB},
      {"slateblue", 0x6A5ACD},
      {"slategray", 0x708090},
      {"slategrey", 0x708090},
      {"snow", 0xFFFAFA},
      {"springgreen", 0x00FF7F},
      {"steelblue", 0x4682B4},
      {"tan", 0xD2B48C},
      {"teal", 0x008080},
      {"thistle", 0xD8BFD8},
      {"tomato", 0xFF6347},
      {"transparent", 0x000000},
      {"turquoise", 0x40E0D0},
      {"violet", 0xEE82EE},
      {"wheat", 0xF5DEB3},
      {"white", 0xFFFFFF},
      {"whitesmoke", 0xF5F5F5},
      {"yellow", 0xFFFF00},
      {"yellowgreen", 0x9ACD32},
      // CSS Color 4 addition
      {"rebeccapurple", 0x663399},
  };
  // clang-format on

  auto it = namedColors.find(value);
  if (it != namedColors.end()) {
    uint32_t hex = it->second;
    Color color = {};
    color.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    color.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
    color.blue = static_cast<float>(hex & 0xFF) / 255.0f;
    color.alpha = (value == "transparent") ? 0.0f : 1.0f;
    color.colorSpace = ColorSpace::SRGB;
    return color;
  }

  return {0, 0, 0, 1, ColorSpace::SRGB};
}
float SVGParserContext::parseLength(const std::string& value, float containerSize) {
  if (value.empty()) {
    return 0;
  }

  char* endPtr = nullptr;
  float num = strtof(value.c_str(), &endPtr);
  if (endPtr == value.c_str()) {
    return 0;
  }

  if (*endPtr == '\0') {
    return num;
  }
  if (strcmp(endPtr, "%") == 0) {
    return num / 100.0f * containerSize;
  }
  if (strcmp(endPtr, "px") == 0) {
    return num;
  }
  if (strcmp(endPtr, "pt") == 0) {
    return num * 1.333333f;
  }
  if (strcmp(endPtr, "em") == 0 || strcmp(endPtr, "rem") == 0) {
    return num * DEFAULT_FONT_SIZE;
  }
  if (strcmp(endPtr, "in") == 0) {
    return num * 96.0f;
  }
  if (strcmp(endPtr, "cm") == 0) {
    return num * 37.795275591f;
  }
  if (strcmp(endPtr, "mm") == 0) {
    return num * 3.7795275591f;
  }

  return num;
}
void SVGParserContext::parseGradientStops(const std::shared_ptr<DOMNode>& element,
                                          std::vector<ColorStop*>& colorStops) {
  auto child = element->getFirstChild();
  while (child) {
    if (child->name == "stop") {
      auto stop = _document->makeNode<ColorStop>();
      stop->offset = parseLength(getAttribute(child, "offset", "0"), 1.0f);
      stop->color = parseColor(getAttribute(child, "stop-color", "#000000"));
      float opacity = parseLength(getAttribute(child, "stop-opacity", "1"), 1.0f);
      stop->color.alpha = opacity;
      colorStops.push_back(stop);
    }
    child = child->getNextSibling();
  }
}
float SVGParserContext::parseLengthEm(const std::string& value, float containerSize,
                                      float fontSize) {
  if (value.empty()) {
    return 0;
  }
  char* endPtr = nullptr;
  float num = strtof(value.c_str(), &endPtr);
  if (endPtr == value.c_str()) {
    return 0;
  }
  if (strcmp(endPtr, "em") == 0 || strcmp(endPtr, "rem") == 0) {
    return num * fontSize;
  }
  return parseLength(value, containerSize);
}
std::vector<float> SVGParserContext::parseViewBox(const std::string& value) {
  if (value.empty()) {
    return {};
  }
  return ParseFloatList(value);
}
PathData SVGParserContext::parsePoints(const std::string& value, bool closed) {
  PathData path;
  if (value.empty()) {
    return path;
  }

  // Parse space/comma-separated float values.
  std::vector<float> points;
  points.reserve(value.size() / 4);
  const char* ptr = value.c_str();
  const char* end = ptr + value.size();
  while (ptr < end) {
    // Skip whitespace and commas.
    while (ptr < end && (std::isspace(*ptr) || *ptr == ',')) {
      ++ptr;
    }
    if (ptr >= end) {
      break;
    }
    char* numEnd = nullptr;
    float num = strtof(ptr, &numEnd);
    if (numEnd == ptr) {
      break;
    }
    points.push_back(num);
    ptr = numEnd;
  }

  if (points.size() >= 2) {
    path.moveTo(points[0], points[1]);
    for (size_t i = 2; i + 1 < points.size(); i += 2) {
      path.lineTo(points[i], points[i + 1]);
    }
    if (closed) {
      path.close();
    }
  }

  return path;
}
static std::string TrimWhitespace(const std::string& value) {
  size_t first = 0;
  while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first])) != 0) {
    ++first;
  }
  size_t last = value.size();
  while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1])) != 0) {
    --last;
  }
  return value.substr(first, last - first);
}

std::string SVGParserContext::resolveUrl(const std::string& url) {
  std::string value = TrimWhitespace(url);
  if (value.empty()) {
    return "";
  }
  // Handle CSS url(#id), url("#id") and url('#id') forms. Computed SVG
  // presentation attributes emitted by Chromium commonly retain the quotes;
  // including the closing quote in the lookup key makes the gradient/filter
  // reference miss and leaves the painter black.
  if (value.compare(0, 4, "url(") == 0) {
    size_t end = value.rfind(')');
    if (end != std::string::npos && end >= 4) {
      std::string inner = TrimWhitespace(value.substr(4, end - 4));
      if (inner.size() >= 2 && ((inner.front() == '"' && inner.back() == '"') ||
                                (inner.front() == '\'' && inner.back() == '\''))) {
        inner = TrimWhitespace(inner.substr(1, inner.size() - 2));
      }
      if (!inner.empty() && inner.front() == '#') {
        return inner.substr(1);
      }
    }
  }
  // Handle #id format.
  if (value[0] == '#') {
    return value.substr(1);
  }
  return value;
}
std::pair<float, float> SVGParserContext::parseFilterOffset(const std::shared_ptr<DOMNode>& node) {
  std::string dx = getAttribute(node, "dx", "0");
  std::string dy = getAttribute(node, "dy", "0");
  return {strtof(dx.c_str(), nullptr), strtof(dy.c_str(), nullptr)};
}
std::pair<float, float> SVGParserContext::parseFilterBlur(const std::shared_ptr<DOMNode>& node) {
  std::string stdDeviation = getAttribute(node, "stdDeviation", "0");
  auto values = ParseFloatList(stdDeviation);
  float blurX = values.empty() ? 0 : values[0];
  float blurY = values.size() > 1 ? values[1] : blurX;
  return {blurX, blurY};
}
Color SVGParserContext::parseFilterColorMatrix(const std::shared_ptr<DOMNode>& node) {
  Color color = {0, 0, 0, 1.0f};
  std::string colorMatrix = getAttribute(node, "values");
  if (!colorMatrix.empty()) {
    auto values = ParseFloatList(colorMatrix);
    if (values.size() >= 19) {
      color.red = values[4];
      color.green = values[9];
      color.blue = values[14];
      color.alpha = values[18];
    }
  }
  return color;
}
DropShadowFilter* SVGParserContext::createDropShadow(float offsetX, float offsetY, float blurX,
                                                     float blurY, const Color& color,
                                                     bool shadowOnly) {
  auto dropShadow = _document->makeNode<DropShadowFilter>();
  dropShadow->offsetX = offsetX;
  dropShadow->offsetY = offsetY;
  dropShadow->blurX = blurX;
  dropShadow->blurY = blurY;
  dropShadow->color = color;
  dropShadow->shadowOnly = shadowOnly;
  return dropShadow;
}

void SVGParserContext::registerFilterAnimationTarget(
    LayerFilter* filterNode, const std::shared_ptr<DOMNode>& primaryElement,
    const std::shared_ptr<DOMNode>& secondaryElement) {
  if (filterNode == nullptr) {
    return;
  }
  // Only register the filter when at least one contributing fe* primitive carries SMIL
  // animations. Filters without animations must stay unregistered: an id + nodeMap entry with
  // no AnimationObject referencing it trips the verifier's unreferenced-resource check (and
  // would needlessly bloat exported SVG with the id attribute).
  if (!hasSmilAnimation(primaryElement) && !hasSmilAnimation(secondaryElement)) {
    return;
  }
  if (filterNode->nodeType() == NodeType::TextureFilter) {
    // Texture animations are rejected by the SMIL parser, so keep the contributing primitive
    // mappings for diagnostics without assigning an otherwise-unreferenced filter id.
    registerFeAnimationTarget(primaryElement, filterNode);
    registerFeAnimationTarget(secondaryElement, filterNode);
    return;
  }
  // Assign an id and register so AnimationObject.target can resolve the filter node at runtime
  // and in tests. Without this, findNode(filterId) would return nullptr.
  if (filterNode->id.empty()) {
    filterNode->id = generateUniqueId("anim_filter");
  }
  detail::DocumentAccess::RegisterNode(*_document, filterNode, filterNode->id);
  // Record each fe* primitive → filter mapping so registerAnimatedElement can route <animate>
  // children of feGaussianBlur/feOffset to this filter node. A single DropShadowFilter is built
  // from multiple fe* primitives, so multiple DOM keys map to the same filter.
  // fe* elements are not graphics elements (convertToLayer never visits them), so we also
  // populate _animatedNodeMap here — registerAnimatedElement would otherwise never be called
  // for fe* and buildAnimation would skip their <animate> children.
  registerFeAnimationTarget(primaryElement, filterNode);
  registerFeAnimationTarget(secondaryElement, filterNode);
}

bool SVGParserContext::hasSmilAnimation(const std::shared_ptr<DOMNode>& element) const {
  return element != nullptr && _smilAnimations.find(element.get()) != _smilAnimations.end();
}

void SVGParserContext::registerFeAnimationTarget(const std::shared_ptr<DOMNode>& feElement,
                                                 LayerFilter* filterNode) {
  if (feElement == nullptr || filterNode == nullptr) {
    return;
  }
  _feToFilterMap[feElement.get()] = filterNode;
  // Only register AnimatedNodeInfo when the fe* actually has SMIL animation children;
  // otherwise buildAnimation would still pick it up and emit an empty AnimationObject.
  if (!hasSmilAnimation(feElement)) {
    return;
  }
  AnimatedNodeInfo info = {};
  info.targetFilter = filterNode;
  info.targetId = filterNode->id;
  info.domElement = feElement;
  _animatedNodeMap[feElement.get()].push_back(std::move(info));
}

// Parse a CSS style string into a property map. Later properties override earlier ones.
// Handles parenthesized values (e.g., color(display-p3 ...)) by tracking parenthesis depth.
static void ParseStyleString(const std::string& styleStr,
                             std::unordered_map<std::string, std::string>& out) {
  size_t pos = 0;
  while (pos < styleStr.size()) {
    // Consecutive separators produce empty declarations; consume them together so the next
    // property name does not keep a leading ";".
    while (pos < styleStr.size() &&
           (std::isspace(static_cast<unsigned char>(styleStr[pos])) || styleStr[pos] == ';')) {
      ++pos;
    }
    // Skip CSS comments.
    if (pos + 1 < styleStr.size() && styleStr[pos] == '/' && styleStr[pos + 1] == '*') {
      auto commentEnd = styleStr.find("*/", pos + 2);
      pos = (commentEnd == std::string::npos) ? styleStr.size() : commentEnd + 2;
      continue;
    }
    size_t colonPos = styleStr.find(':', pos);
    if (colonPos == std::string::npos) {
      break;
    }
    std::string propName = styleStr.substr(pos, colonPos - pos);
    size_t propStart = propName.find_first_not_of(" \t");
    size_t propEnd = propName.find_last_not_of(" \t");
    if (propStart != std::string::npos && propEnd != std::string::npos) {
      propName = propName.substr(propStart, propEnd - propStart + 1);
    }
    size_t searchStart = colonPos + 1;
    size_t semicolonPos = std::string::npos;
    int parenDepth = 0;
    for (size_t i = searchStart; i < styleStr.size(); i++) {
      if (styleStr[i] == '(') {
        parenDepth++;
      } else if (styleStr[i] == ')') {
        parenDepth--;
      } else if (styleStr[i] == ';' && parenDepth == 0) {
        semicolonPos = i;
        break;
      }
    }
    if (semicolonPos == std::string::npos) {
      semicolonPos = styleStr.size();
    }
    std::string propValue = styleStr.substr(colonPos + 1, semicolonPos - colonPos - 1);
    size_t valStart = propValue.find_first_not_of(" \t");
    size_t valEnd = propValue.find_last_not_of(" \t");
    if (valStart != std::string::npos && valEnd != std::string::npos) {
      propValue = propValue.substr(valStart, valEnd - valStart + 1);
    }
    if (!propName.empty() && !propValue.empty()) {
      out[propName] = propValue;
    }
    pos = semicolonPos + 1;
  }
}
std::string SVGParserContext::getAttribute(const std::shared_ptr<DOMNode>& node,
                                           const std::string& name,
                                           const std::string& defaultValue) {
  // CSS priority: style attribute > presentation attribute > CSS class rules
  // The cached style properties map merges both style attribute and class rules,
  // with style attribute values overriding class rule values.
  const auto& styleProps = getStyleProperties(node);
  auto styleIt = styleProps.find(name);
  if (styleIt != styleProps.end()) {
    return styleIt->second;
  }

  // Fallback: check for direct attribute (presentation attribute).
  auto* directValue = node->findAttribute(name);
  if (directValue) {
    return *directValue;
  }

  return defaultValue;
}
const std::unordered_map<std::string, std::string>& SVGParserContext::getStyleProperties(
    const std::shared_ptr<DOMNode>& node) {
  auto cacheIt = _stylePropertiesCache.find(node.get());
  if (cacheIt != _stylePropertiesCache.end()) {
    return cacheIt->second;
  }

  auto* classPtr = node->findAttribute("class");
  auto* stylePtr = node->findAttribute("style");
  bool hasClass = classPtr && !classPtr->empty();
  bool hasStyle = stylePtr && !stylePtr->empty();

  if (!hasClass && !hasStyle) {
    return _stylePropertiesCache[node.get()];
  }

  auto& result = _stylePropertiesCache[node.get()];

  // CSS class rules (lowest priority): parse all matching classes. The concatenated declarations
  // parse the same as applying each class rule in order.
  if (hasClass) {
    ParseStyleString(CollectSvgClassDeclarations(_cssClassRules, node), result);
  }

  // Style attribute (highest priority): overwrites class rules.
  if (hasStyle) {
    ParseStyleString(*stylePtr, result);
  }

  return result;
}
std::string SVGParserContext::getHrefAttribute(const std::shared_ptr<DOMNode>& node) {
  auto href = getAttribute(node, "href");
  if (!href.empty()) {
    return href;
  }
  return getAttribute(node, "xlink:href");
}
Image* SVGParserContext::registerImageResource(const std::string& imageSource) {
  if (imageSource.empty()) {
    return nullptr;
  }

  // Check if this image source has already been registered.
  auto it = _imageSourceToId.find(imageSource);
  if (it != _imageSourceToId.end()) {
    return it->second;
  }

  // Generate a unique image ID that doesn't conflict with existing SVG IDs.
  std::string imageId = generateUniqueId("image");

  // Create and add the image resource to the document.
  auto imageNode = _document->makeNode<Image>();
  imageNode->id = imageId;
  imageNode->filePath = imageSource;

  // Cache the mapping.
  _imageSourceToId[imageSource] = imageNode;

  return imageNode;
}
std::string SVGParserContext::registerPathDataResource(PathData* pathData) {
  std::string pathId = generateUniqueId("path");
  pathData->id = pathId;
  return pathId;
}
// Helper function to check if two VectorElement nodes are the same geometry.
static bool isSameGeometry(const Element* a, const Element* b) {
  if (!a || !b || a->nodeType() != b->nodeType()) {
    return false;
  }

  switch (a->nodeType()) {
    case NodeType::Rectangle: {
      auto rectA = static_cast<const Rectangle*>(a);
      auto rectB = static_cast<const Rectangle*>(b);
      return rectA->position.x == rectB->position.x && rectA->position.y == rectB->position.y &&
             rectA->size.width == rectB->size.width && rectA->size.height == rectB->size.height &&
             rectA->roundness == rectB->roundness;
    }
    case NodeType::Ellipse: {
      auto ellipseA = static_cast<const Ellipse*>(a);
      auto ellipseB = static_cast<const Ellipse*>(b);
      return ellipseA->position.x == ellipseB->position.x &&
             ellipseA->position.y == ellipseB->position.y &&
             ellipseA->size.width == ellipseB->size.width &&
             ellipseA->size.height == ellipseB->size.height;
    }
    case NodeType::Path: {
      auto pathA = static_cast<const Path*>(a);
      auto pathB = static_cast<const Path*>(b);
      if (!pathA->data || !pathB->data) {
        return pathA->data == pathB->data;
      }
      return pathA->data->verbs() == pathB->data->verbs() &&
             pathA->data->points() == pathB->data->points();
    }
    default:
      return false;
  }
}

// Check if a layer is a simple shape layer (contains exactly one geometry and one Fill or Stroke).
static bool isSimpleShapeLayer(const Layer* layer, const Element*& outGeometry,
                               const Element*& outPainter) {
  if (!layer || layer->contents.size() != 2) {
    return false;
  }
  // Invisible layers (e.g., mask reference layers) must not be merged with visible layers,
  // even when they share the same geometry. Otherwise the visible layer's painter would be
  // pulled into the invisible layer and disappear from the final output.
  if (!layer->visible) {
    return false;
  }
  if (!layer->children.empty() || !layer->filters.empty() || !layer->styles.empty()) {
    return false;
  }
  if (layer->mask != nullptr) {
    return false;
  }
  if (!layer->matrix.isIdentity() || layer->alpha != 1.0f) {
    return false;
  }

  const auto* first = layer->contents[0];
  const auto* second = layer->contents[1];

  // Check if first is geometry and second is painter.
  bool firstIsGeometry =
      (first->nodeType() == NodeType::Rectangle || first->nodeType() == NodeType::Ellipse ||
       first->nodeType() == NodeType::Path);
  bool secondIsPainter =
      (second->nodeType() == NodeType::Fill || second->nodeType() == NodeType::Stroke);

  if (firstIsGeometry && secondIsPainter) {
    outGeometry = first;
    outPainter = second;
    return true;
  }
  return false;
}
void SVGParserContext::mergeAdjacentLayers(std::vector<Layer*>& layers) {
  if (layers.size() < 2) {
    return;
  }

  // Merging replaces both layers with a new node that only copies the id, so any animation bound to
  // the original target would resolve against a node that is no longer in the tree. Keep such
  // layers intact.
  std::unordered_set<const Layer*> animatedTargets = {};
  for (const auto& entry : _animatedNodeMap) {
    for (const auto& info : entry.second) {
      if (info.targetLayer != nullptr) {
        animatedTargets.insert(info.targetLayer);
      }
    }
  }

  std::vector<Layer*> merged;
  size_t i = 0;

  while (i < layers.size()) {
    const Element* geomA = nullptr;
    const Element* painterA = nullptr;

    if (isSimpleShapeLayer(layers[i], geomA, painterA)) {
      // Check if the next layer has the same geometry.
      if (i + 1 < layers.size()) {
        const Element* geomB = nullptr;
        const Element* painterB = nullptr;

        if (isSimpleShapeLayer(layers[i + 1], geomB, painterB) && isSameGeometry(geomA, geomB) &&
            animatedTargets.count(layers[i]) == 0 && animatedTargets.count(layers[i + 1]) == 0) {
          // Merge: one has Fill, the other has Stroke.
          bool aHasFill = (painterA->nodeType() == NodeType::Fill);
          bool bHasFill = (painterB->nodeType() == NodeType::Fill);

          if (aHasFill != bHasFill) {
            // Create merged layer.
            auto mergedLayer = _document->makeNode<Layer>();
            mergedLayer->id = layers[i]->id;

            // Move geometry from first layer.
            mergedLayer->contents.push_back(layers[i]->contents[0]);

            // Add Fill first, then Stroke (standard order).
            if (aHasFill) {
              mergedLayer->contents.push_back(layers[i]->contents[1]);
              mergedLayer->contents.push_back(layers[i + 1]->contents[1]);
            } else {
              mergedLayer->contents.push_back(layers[i + 1]->contents[1]);
              mergedLayer->contents.push_back(layers[i]->contents[1]);
            }

            merged.push_back(mergedLayer);
            i += 2;  // Skip both layers.
            continue;
          }
        }
      }
    }

    // No merge, keep the layer as is.
    merged.push_back(layers[i]);
    i++;
  }

  layers = std::move(merged);
}
void SVGParserContext::collectAllIds(const std::shared_ptr<DOMNode>& node) {
  if (!node) {
    return;
  }

  // Collect id from this node.
  auto* idPtr = node->findAttribute("id");
  if (idPtr && !idPtr->empty()) {
    const std::string& id = *idPtr;
    _existingIds.insert(id);
    _elementsById[id] = node;
    // Also collect referenceable elements (mask, clipPath, filter, etc.) to _defs,
    // even if they are defined inline (not inside <defs>).
    const auto& name = node->name;
    if (name == "mask" || name == "clipPath" || name == "filter" || name == "marker" ||
        name == "linearGradient" || name == "radialGradient" || name == "pattern") {
      _defs[id] = node;
    }
  }

  // Recursively collect from children.
  auto child = node->getFirstChild();
  while (child) {
    _parents[child.get()] = node;
    collectAllIds(child);
    child = child->getNextSibling();
  }
}
void SVGParserContext::countColorSourceReferences(const std::shared_ptr<DOMNode>& root) {
  // Traverse all elements and count references to gradients/patterns.
  auto child = root->getFirstChild();
  while (child) {
    if (child->name != "defs") {
      countColorSourceReferencesInElement(child);
    }
    child = child->getNextSibling();
  }
}
void SVGParserContext::countColorSourceReferencesInElement(
    const std::shared_ptr<DOMNode>& element) {
  if (!element) {
    return;
  }

  countUrlReference(getAttribute(element, "fill"));
  countUrlReference(getAttribute(element, "stroke"));

  // Recurse into children.
  auto child = element->getFirstChild();
  while (child) {
    countColorSourceReferencesInElement(child);
    child = child->getNextSibling();
  }
}
std::string SVGParserContext::generateUniqueId(const std::string& prefix) {
  std::string id;
  do {
    id = prefix + std::to_string(_nextGeneratedId++);
  } while (_existingIds.count(id) > 0 || (_document && _document->findNode(id) != nullptr));
  _existingIds.insert(id);
  return id;
}
void SVGParserContext::countUrlReference(const std::string& attrValue) {
  if (!attrValue.empty() && attrValue.compare(0, 4, "url(") == 0) {
    std::string refId = resolveUrl(attrValue);
    auto it = _defs.find(refId);
    if (it != _defs.end()) {
      const auto& defName = it->second->name;
      if (defName == "linearGradient" || defName == "radialGradient" || defName == "pattern") {
        _colorSourceRefCount[refId]++;
      }
    }
  }
}
std::string SVGParserContext::generateColorSourceId() {
  return generateUniqueId("color");
}
void SVGParserContext::parseCustomData(const std::shared_ptr<DOMNode>& element, Node* node) {
  if (!element || !node) {
    return;
  }

  // Iterate through all attributes and find data-* ones.
  for (const auto& attr : element->attributes) {
    if (attr.name.length() > 5 && attr.name.compare(0, 5, "data-") == 0) {
      // Remove "data-" prefix and store in customData.
      auto key = attr.name.substr(5);
      if (IsValidCustomDataKey(key)) {
        node->customData[std::move(key)] = attr.value;
      }
    }
  }
}
ColorSource* SVGParserContext::getColorSourceForRef(const std::string& refId,
                                                    const Rect& shapeBounds, bool contextPaint) {
  auto defIt = _defs.find(refId);
  if (defIt == _defs.end()) {
    return nullptr;
  }

  const auto& defNode = defIt->second;
  const auto& defName = defNode->name;
  SVGValueScope<float> widthScope(_viewBoxWidth);
  SVGValueScope<float> heightScope(_viewBoxHeight);
  if (contextPaint) {
    _viewBoxWidth = _contextViewport.x;
    _viewBoxHeight = _contextViewport.y;
  }
  const auto& bounds = contextPaint ? _contextBounds : shapeBounds;

  // Check if this reference is used multiple times.
  int refCount = 0;
  auto countIt = _colorSourceRefCount.find(refId);
  if (countIt != _colorSourceRefCount.end()) {
    refCount = countIt->second;
  }
  if (contextPaint) refCount = 1;

  // Don't cache gradients/patterns that use objectBoundingBox units, because their coordinates
  // depend on the referencing shape's bounds and differ for each usage.
  if (refCount > 1) {
    std::string unitsAttr;
    if (defName == "linearGradient" || defName == "radialGradient") {
      unitsAttr = getAttribute(defNode, "gradientUnits", "objectBoundingBox");
    } else if (defName == "pattern") {
      unitsAttr = getAttribute(defNode, "patternUnits", "objectBoundingBox");
    }
    if (unitsAttr == "objectBoundingBox") {
      refCount = 1;
    }
  }

  // User-space percentages are relative to the current viewport, which may differ between uses.
  auto cacheKey =
      refId + ":" + std::to_string(_viewBoxWidth) + ":" + std::to_string(_viewBoxHeight);
  // If refCount > 1, check if we already created a resource for this ref and viewport.
  if (refCount > 1) {
    auto cacheIt = _colorSourceCache.find(cacheKey);
    if (cacheIt != _colorSourceCache.end()) {
      return cacheIt->second;
    }
  }

  // Convert the SVG def to a ColorSource.
  Gradient* colorSource = nullptr;
  if (defName == "linearGradient") {
    colorSource = convertLinearGradient(defNode, bounds);
  } else if (defName == "radialGradient") {
    colorSource = convertRadialGradient(defNode, bounds);
  } else if (defName == "pattern") {
    _document->errors.push_back("svg: pattern paint on this geometry requires vector expansion");
    return nullptr;
  }

  if (!colorSource) {
    return nullptr;
  }
  if (contextPaint) {
    tgfx::Matrix inverse;
    if (!ToTGFX(_contextPaintTransform).invert(&inverse)) return nullptr;
    Matrix matrix = {inverse.getScaleX(), inverse.getSkewY(),      inverse.getSkewX(),
                     inverse.getScaleY(), inverse.getTranslateX(), inverse.getTranslateY()};
    colorSource->matrix = matrix * colorSource->matrix;
  }

  parseCustomData(defNode, colorSource);

  if (refCount > 1) {
    colorSource->id = generateColorSourceId();
    _colorSourceCache[cacheKey] = colorSource;
  } else {
    colorSource->id.clear();
  }
  return colorSource;
}

void SVGParserContext::collectSMILAnimations(const std::shared_ptr<DOMNode>& node) {
  if (!node) {
    return;
  }

  // Non-graphics subtrees cannot host SMIL animations on their children, so skip them entirely.
  // <defs>, <filter> and <mask> are NOT skipped: filter primitives carry <animate> elements that
  // drive blur/offset channels (see registerAnimatedElement's fe* branch and
  // SMILAnimationParser::resolveAnimateTarget's filter mapping), and mask content can animate too.
  // Definitions that never host animations (gradients, patterns, markers, clipPath) are skipped by
  // their own entries below.
  const auto& name = node->name;
  if (name == "style" || name == "title" || name == "desc" || name == "metadata" ||
      name == "clipPath" || name == "marker" || name == "linearGradient" ||
      name == "radialGradient" || name == "pattern") {
    return;
  }

  // Collect SMIL animation children of this element. SMIL elements target their parent graphics
  // element, so we group them by the parent node pointer. mpath is a child of animateMotion and
  // is handled when the animateMotion is parsed, not here.
  // For fe* filter primitives (feGaussianBlur/feOffset/...), only <animate>/<set> are meaningful
  // (driving the filter's blur/offset channels); <animateTransform>/<animateMotion> have no
  // PAGX channel to drive on a filter node, so they are not collected to avoid dead entries.
  bool isFilterPrimitive = !name.empty() && name.compare(0, 2, "fe") == 0;
  SMILAnimationGroup group = {};
  bool hasAnimation = false;
  auto child = node->getFirstChild();
  while (child) {
    const auto& childName = child->name;
    if (childName == "animate") {
      group.animates.push_back(child);
      hasAnimation = true;
    } else if (!isFilterPrimitive && childName == "animateTransform") {
      group.animateTransforms.push_back(child);
      hasAnimation = true;
    } else if (!isFilterPrimitive && childName == "animateMotion") {
      group.animateMotions.push_back(child);
      hasAnimation = true;
    } else if (childName == "set") {
      group.sets.push_back(child);
      hasAnimation = true;
    }
    child = child->getNextSibling();
  }
  if (hasAnimation) {
    _smilAnimations[node.get()] = std::move(group);
  }

  // Recurse into children.
  child = node->getFirstChild();
  while (child) {
    collectSMILAnimations(child);
    child = child->getNextSibling();
  }
}

std::string SVGParserContext::registerAnimatedElement(const std::shared_ptr<DOMNode>& element,
                                                      Layer* layer, Layer* contentLayer) {
  if (!element || !layer) {
    return {};
  }
  auto it = _smilAnimations.find(element.get());
  if (it == _smilAnimations.end()) {
    return {};
  }

  // Ensure the Layer has an id so AnimationObject.target can reference it. SVG elements with an
  // explicit id attribute set layer->id directly during convertToLayer, but that path does not
  // register the id in the document's nodeMap. Register here so findNode(target) succeeds at
  // runtime and in tests.
  if (layer->id.empty()) {
    layer->id = generateUniqueId("anim_layer");
  }
  detail::DocumentAccess::RegisterNode(*_document, layer, layer->id);

  AnimatedNodeInfo info = {};
  info.targetLayer = layer;
  info.contentLayer = contentLayer ? contentLayer : layer;
  info.targetId = layer->id;
  info.domElement = element;
  // animateTransform/animateMotion bake their keyframes into Matrix values on the Layer's
  // runtime "matrix" channel (see SMILAnimationParser::parseAnimateTransform), so no Group host
  // node is needed — the Layer itself carries the transform animation.

  _animatedNodeMap[element.get()].push_back(std::move(info));
  return layer->id;
}

// A matrix channel replaces the target layer's static matrix at runtime. Consumers that render the
// document without evaluating the timeline (design canvases, static exports) only see the shipped
// matrix, so a layer positioned solely by the animation would collapse to the parent origin.
// Mirror the first keyframe onto layers that carry no authored transform of their own.
static void BakeFirstMatrixKeyframe(const Animation* animation, PAGXDocument* document) {
  if (animation == nullptr || document == nullptr) {
    return;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr || object->target.empty()) {
      continue;
    }
    auto* node = document->findNode(object->target);
    if (node == nullptr || node->nodeType() != NodeType::Layer) {
      continue;
    }
    auto* layer = static_cast<Layer*>(node);
    if (!layer->matrix.isIdentity() || layer->layout != LayoutMode::None) {
      continue;
    }
    for (auto* channel : object->channels) {
      if (channel == nullptr || channel->name != "matrix" ||
          channel->valueType() != ChannelValueType::Matrix) {
        continue;
      }
      auto* matrixChannel = static_cast<TypedChannel<Matrix>*>(channel);
      if (matrixChannel->keyframes.empty() || matrixChannel->keyframes.front().time != 0) {
        continue;
      }
      layer->matrix = matrixChannel->keyframes.front().value;
      break;
    }
  }
}

// With the pivot hoisted onto a parent layer, the animated layer only needs the rotation part of
// each keyframe. Rewrite M as T(-p) * M * T(p) so the composed transform stays identical while the
// translation components collapse to zero for pure rotations.
static void NormalizePivotKeyframes(
    const Animation* animation, PAGXDocument* document,
    const std::unordered_map<const Layer*, std::pair<float, float>>& pivots) {
  if (animation == nullptr || document == nullptr || pivots.empty()) {
    return;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr || object->target.empty()) {
      continue;
    }
    auto* node = document->findNode(object->target);
    if (node == nullptr || node->nodeType() != NodeType::Layer) {
      continue;
    }
    auto* layer = static_cast<Layer*>(node);
    auto pivotIt = pivots.find(layer);
    if (pivotIt == pivots.end()) {
      continue;
    }
    const float pivotX = pivotIt->second.first;
    const float pivotY = pivotIt->second.second;
    for (auto* channel : object->channels) {
      if (channel == nullptr || channel->name != "matrix" ||
          channel->valueType() != ChannelValueType::Matrix) {
        continue;
      }
      auto* matrixChannel = static_cast<TypedChannel<Matrix>*>(channel);
      for (auto& keyframe : matrixChannel->keyframes) {
        const Matrix& value = keyframe.value;
        keyframe.value.tx = value.tx + (value.a * pivotX + value.c * pivotY) - pivotX;
        keyframe.value.ty = value.ty + (value.b * pivotX + value.d * pivotY) - pivotY;
      }
    }
  }
}

// SMIL time values are converted with the animation frame rate PAGX stores in Animation::frameRate;
// keeping one constant here means keyframe indices and the serialized metadata always agree.
constexpr float kAnimationFrameRate = 60.0f;

void SVGParserContext::buildAnimation(Layer* rootLayer) {
  if (_animatedNodeMap.empty() || !rootLayer) {
    return;
  }
  auto* animation = SMILAnimationParser::buildAnimation(*this, _document.get(), _smilAnimations,
                                                        _animatedNodeMap, kAnimationFrameRate);
  if (animation == nullptr) {
    return;
  }
  animation->id = generateUniqueId("smil_anim");
  detail::DocumentAccess::RegisterNode(*_document, animation, animation->id);
  _document->animations.push_back(animation);
  NormalizePivotKeyframes(animation, _document.get(), _pivotNormalizedLayers);
  BakeFirstMatrixKeyframe(animation, _document.get());

  // Attach an AnimationTimeline to the root layer so the runtime activates this animation.
  auto timeline = std::make_unique<AnimationTimeline>();
  timeline->animationId = animation->id;
  timeline->playing = true;
  rootLayer->timelines.push_back(std::move(timeline));
}

}  // namespace pagx
