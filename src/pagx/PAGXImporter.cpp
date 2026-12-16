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

#include "pagx/PAGXImporter.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/DataConverter.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateMachineInput.h"
#include "pagx/nodes/StateMachineTimeline.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TransitionCondition.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Color.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImportFormat.h"
#include "pagx/utils/ImportResources.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextureFilterUtils.h"
#include "pagx/xml/XMLDOM.h"

namespace pagx {

//==============================================================================
// Forward declarations and utility functions
//==============================================================================

static const std::string& EmptyString() {
  static const std::string empty = {};
  return empty;
}

static void ReportError(PAGXDocument* doc, const DOMNode* node, const std::string& message) {
  auto fullMessage = "line " + std::to_string(node->line) + ": " + message;
  doc->errors.push_back(fullMessage);
  doc->diagnostics.push_back({node->line, message});
#if DEBUG
  LOGE("%s", fullMessage.c_str());
#endif
}

static void ReportWarning(PAGXDocument* doc, const DOMNode* node, const std::string& message) {
  auto fullMessage = "warning: line " + std::to_string(node->line) + ": " + message;
  doc->errors.push_back(fullMessage);
  doc->diagnostics.push_back({node->line, message});
#if DEBUG
  LOGE("%s", fullMessage.c_str());
#endif
}

static const std::string& GetAttribute(const DOMNode* node, const std::string& name,
                                       const std::string& defaultValue = EmptyString());
static float GetFloatAttribute(const DOMNode* node, const std::string& name, float defaultValue = 0,
                               PAGXDocument* doc = nullptr);
static int GetIntAttribute(const DOMNode* node, const std::string& name, int defaultValue = 0,
                           PAGXDocument* doc = nullptr);
static int64_t GetInt64Attribute(const DOMNode* node, const std::string& name,
                                 int64_t defaultValue = 0, PAGXDocument* doc = nullptr);
static bool GetBoolAttribute(const DOMNode* node, const std::string& name,
                             bool defaultValue = false, PAGXDocument* doc = nullptr);
static Point ParsePoint(const std::string& str, bool* outValid = nullptr);
static Size ParseSize(const std::string& str, bool* outValid = nullptr);
static Rect ParseRect(const std::string& str, bool* outValid = nullptr);
static bool ParseFiniteFloatList(const std::string& text, std::vector<float>* values);
static Point GetPointAttribute(const DOMNode* node, const char* name, Point defaultValue,
                               PAGXDocument* doc);
static Size GetSizeAttribute(const DOMNode* node, const char* name, Size defaultValue,
                             PAGXDocument* doc);
static Rect GetRectAttribute(const DOMNode* node, const char* name, Rect defaultValue,
                             PAGXDocument* doc);
static Color GetColorAttribute(const DOMNode* node, const char* name, PAGXDocument* doc);

template <typename EnumType>
static EnumType GetEnumAttribute(const DOMNode* node, const char* name,
                                 const std::string& defaultStr, PAGXDocument* doc,
                                 EnumType (*fromString)(const std::string&),
                                 bool (*isValid)(const std::string&)) {
  auto& str = GetAttribute(node, name, defaultStr);
  if (!isValid(str)) {
    ReportError(doc, node,
                "Invalid value '" + str + "' for '" + std::string(name) + "' attribute.");
    return fromString(defaultStr);
  }
  return fromString(str);
}

#define GET_ENUM(node, name, defaultStr, doc, EnumType)                         \
  GetEnumAttribute<EnumType>(node, name, defaultStr, doc, EnumType##FromString, \
                             IsValid##EnumType##String)

// Forward declarations for parse functions
static void ParseDocument(const DOMNode* root, PAGXDocument* doc);
static void ParseResources(const DOMNode* node, PAGXDocument* doc);
static void ParseAnimations(const DOMNode* node, std::vector<Node*>* animations, PAGXDocument* doc);
static Layer* ParseLayer(const DOMNode* node, PAGXDocument* doc);
static void ParseContents(const DOMNode* node, Layer* layer, PAGXDocument* doc);
static void ParseStyles(const DOMNode* node, Layer* layer, PAGXDocument* doc);
static void ParseFilters(const DOMNode* node, Layer* layer, PAGXDocument* doc);
static void ParseLayerTimelines(const DOMNode* node, Layer* layer, PAGXDocument* doc);
static Element* ParseElement(const DOMNode* node, PAGXDocument* doc);
static ColorSource* ParseColorSource(const DOMNode* node, PAGXDocument* doc);
static LayerStyle* ParseLayerStyle(const DOMNode* node, PAGXDocument* doc);
static LayerFilter* ParseLayerFilter(const DOMNode* node, PAGXDocument* doc);
static ViewModel* ParseViewModel(const DOMNode* node, PAGXDocument* doc);
static DataBind* ParseDataBind(const DOMNode* node, PAGXDocument* doc);
static DataConverter* ParseDataConverter(const DOMNode* node, PAGXDocument* doc);
static Rectangle* ParseRectangle(const DOMNode* node, PAGXDocument* doc);
static Ellipse* ParseEllipse(const DOMNode* node, PAGXDocument* doc);
static Polystar* ParsePolystar(const DOMNode* node, PAGXDocument* doc);
static Path* ParsePath(const DOMNode* node, PAGXDocument* doc);
static Text* ParseText(const DOMNode* node, PAGXDocument* doc);
static Fill* ParseFill(const DOMNode* node, PAGXDocument* doc);
static Stroke* ParseStroke(const DOMNode* node, PAGXDocument* doc);
static TrimPath* ParseTrimPath(const DOMNode* node, PAGXDocument* doc);
static RoundCorner* ParseRoundCorner(const DOMNode* node, PAGXDocument* doc);
static MergePath* ParseMergePath(const DOMNode* node, PAGXDocument* doc);
static TextModifier* ParseTextModifier(const DOMNode* node, PAGXDocument* doc);
static TextPath* ParseTextPath(const DOMNode* node, PAGXDocument* doc);
static TextBox* ParseTextBox(const DOMNode* node, PAGXDocument* doc);
static void ConvertSiblingTextLayoutToTextBox(const DOMNode* node, std::vector<Element*>& contents,
                                              const std::string& containerName, PAGXDocument* doc);
static Repeater* ParseRepeater(const DOMNode* node, PAGXDocument* doc);
static Group* ParseGroup(const DOMNode* node, PAGXDocument* doc);
static RangeSelector* ParseRangeSelector(const DOMNode* node, PAGXDocument* doc);
static SolidColor* ParseSolidColor(const DOMNode* node, PAGXDocument* doc);
static LinearGradient* ParseLinearGradient(const DOMNode* node, PAGXDocument* doc);
static RadialGradient* ParseRadialGradient(const DOMNode* node, PAGXDocument* doc);
static ConicGradient* ParseConicGradient(const DOMNode* node, PAGXDocument* doc);
static DiamondGradient* ParseDiamondGradient(const DOMNode* node, PAGXDocument* doc);
static ImagePattern* ParseImagePattern(const DOMNode* node, PAGXDocument* doc);
static ColorStop* ParseColorStop(const DOMNode* node, PAGXDocument* doc);
static Image* ParseImage(const DOMNode* node, PAGXDocument* doc);
static PathData* ParsePathData(const DOMNode* node, PAGXDocument* doc);
static Composition* ParseComposition(const DOMNode* node, PAGXDocument* doc);
static Font* ParseFont(const DOMNode* node, PAGXDocument* doc);
static Glyph* ParseGlyph(const DOMNode* node, PAGXDocument* doc);
static GlyphRun* ParseGlyphRun(const DOMNode* node, PAGXDocument* doc);
static GlassStyle* ParseGlassStyle(const DOMNode* node, PAGXDocument* doc);
static DropShadowStyle* ParseDropShadowStyle(const DOMNode* node, PAGXDocument* doc);
static InnerShadowStyle* ParseInnerShadowStyle(const DOMNode* node, PAGXDocument* doc);
static BackgroundBlurStyle* ParseBackgroundBlurStyle(const DOMNode* node, PAGXDocument* doc);
static BlurFilter* ParseBlurFilter(const DOMNode* node, PAGXDocument* doc);
static DropShadowFilter* ParseDropShadowFilter(const DOMNode* node, PAGXDocument* doc);
static InnerShadowFilter* ParseInnerShadowFilter(const DOMNode* node, PAGXDocument* doc);
static BlendFilter* ParseBlendFilter(const DOMNode* node, PAGXDocument* doc);
static ColorMatrixFilter* ParseColorMatrixFilter(const DOMNode* node, PAGXDocument* doc);
static NoiseStyle* ParseNoiseStyle(const DOMNode* node, PAGXDocument* doc);
static NoiseFilter* ParseNoiseFilter(const DOMNode* node, PAGXDocument* doc);
static TextureFilter* ParseTextureFilter(const DOMNode* node, PAGXDocument* doc);

// A `mask="@id"` reference whose target Layer was not yet registered when the owning Layer was
// parsed. A mask layer is commonly authored as a (later-parsed) descendant of the masked layer —
// e.g. the HTML importer attaches the rebuilt mask as an invisible child — so its id is unknown at
// the moment the parent's `mask` attribute is read. These are collected during the layer walk and
// resolved once the whole tree (and therefore `nodeMap`) is complete. See ResolvePendingMasks.
struct PendingMaskRef {
  Layer* owner = nullptr;
  std::string maskId = {};
  const DOMNode* node = nullptr;  // owning Layer's DOM node, for error reporting
};
static std::vector<PendingMaskRef> gPendingMaskRefs = {};

//==============================================================================
// Custom data parsing
//==============================================================================

static void EscapeXML(const std::string& input, std::string& output) {
  for (char c : input) {
    switch (c) {
      case '&':
        output += "&amp;";
        break;
      case '<':
        output += "&lt;";
        break;
      case '>':
        output += "&gt;";
        break;
      case '"':
        output += "&quot;";
        break;
      case '\'':
        output += "&apos;";
        break;
      default:
        output += c;
        break;
    }
  }
}

static void SerializeDOMNode(const DOMNode* node, std::string& output) {
  if (node->type == DOMNodeType::Text) {
    EscapeXML(node->name, output);
    return;
  }
  output += "<";
  output += node->name;
  for (const auto& attr : node->attributes) {
    output += " ";
    output += attr.name;
    output += "=\"";
    EscapeXML(attr.value, output);
    output += "\"";
  }
  if (!node->firstChild) {
    output += "/>";
    return;
  }
  output += ">";
  auto child = node->firstChild;
  while (child) {
    SerializeDOMNode(child.get(), output);
    child = child->nextSibling;
  }
  output += "</";
  output += node->name;
  output += ">";
}

static void ParseCustomData(const DOMNode* xmlNode, Node* node) {
  for (const auto& attr : xmlNode->attributes) {
    if (attr.name.length() > 5 && attr.name.compare(0, 5, "data-") == 0) {
      auto key = attr.name.substr(5);
      if (IsValidCustomDataKey(key)) {
        node->customData[std::move(key)] = attr.value;
      }
    }
  }
}

template <typename T>
static T* makeNodeFromXML(const DOMNode* xmlNode, PAGXDocument* doc,
                          std::optional<NodeType> expectedType = std::nullopt) {
  auto id = GetAttribute(xmlNode, "id");
  // If a node with this ID was pre-registered, reuse it instead of creating a duplicate.
  auto* existing = id.empty() ? nullptr : doc->findNode(id);
  if (existing != nullptr && expectedType.has_value() && existing->nodeType() != *expectedType) {
    // Duplicate ids across different node types cannot be reused as T. Fall through to makeNode,
    // which records the duplicate-id diagnostic and replaces the id index without casting the
    // wrong object.
    existing = nullptr;
  }
  if (existing) {
    ParseCustomData(xmlNode, existing);
    existing->sourceLine = xmlNode->line;
    existing->endLine = xmlNode->endLine;
    return static_cast<T*>(existing);
  }
  auto* node = doc->makeNode<T>(id);
  if (node) {
    ParseCustomData(xmlNode, node);
    node->sourceLine = xmlNode->line;
    node->endLine = xmlNode->endLine;
  }
  return node;
}

//==============================================================================
// Internal parser implementation
//==============================================================================

// Pre-registers a resource node by tag name. Creates an empty node of the correct type and
// registers its ID in nodeMap. Returns true if the tag name is a known resource type.
// NOTE: When adding a new resource type to PAGX, add a corresponding branch here and in
// ParseResource() below.
static bool PreRegisterResource(const DOMNode* node, PAGXDocument* doc) {
  auto id = GetAttribute(node, "id");
  if (id.empty()) {
    return true;
  }
  if (node->name == "Image") {
    doc->makeNode<Image>(id);
  } else if (node->name == "PathData") {
    doc->makeNode<PathData>(id);
  } else if (node->name == "Font") {
    doc->makeNode<Font>(id);
  } else if (node->name == "Composition") {
    doc->makeNode<Composition>(id);
  } else if (node->name == "SolidColor") {
    doc->makeNode<SolidColor>(id);
  } else if (node->name == "LinearGradient") {
    doc->makeNode<LinearGradient>(id);
  } else if (node->name == "RadialGradient") {
    doc->makeNode<RadialGradient>(id);
  } else if (node->name == "ConicGradient") {
    doc->makeNode<ConicGradient>(id);
  } else if (node->name == "DiamondGradient") {
    doc->makeNode<DiamondGradient>(id);
  } else if (node->name == "ImagePattern") {
    doc->makeNode<ImagePattern>(id);
  } else if (node->name == "ViewModel") {
    doc->makeNode<ViewModel>(id);
  } else if (node->name == "DataConverter") {
    doc->makeNode<DataConverter>(id);
  } else {
    return false;
  }
  return true;
}

// Fully parses a resource node by tag name. Pre-registered nodes are reused by makeNodeFromXML.
// Returns true if the tag name is a known resource type.
// NOTE: When adding a new resource type to PAGX, add a corresponding branch here and in
// PreRegisterResource() above.
static bool ParseResource(const DOMNode* node, PAGXDocument* doc) {
  if (node->name == "Image") {
    ParseImage(node, doc);
  } else if (node->name == "PathData") {
    ParsePathData(node, doc);
  } else if (node->name == "Font") {
    ParseFont(node, doc);
  } else if (node->name == "Composition") {
    ParseComposition(node, doc);
  } else if (node->name == "ViewModel") {
    ParseViewModel(node, doc);
  } else if (node->name == "DataConverter") {
    ParseDataConverter(node, doc);
  } else {
    return ParseColorSource(node, doc) != nullptr;
  }
  return true;
}

static void ParseResources(const DOMNode* node, PAGXDocument* doc) {
  // First pass: pre-register all resource IDs so that cross-references via '@id' resolve
  // regardless of XML declaration order.
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      PreRegisterResource(child.get(), doc);
    }
    child = child->nextSibling;
  }

  // Second pass: fully parse each resource. Pre-registered nodes are reused by makeNodeFromXML.
  child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    if (!ParseResource(current.get(), doc)) {
      ReportError(doc, current.get(),
                  "Element '" + current->name +
                      "' is not allowed in 'Resources'."
                      " Expected: Image, PathData, Composition, Font,"
                      " ViewModel, DataConverter, SolidColor, LinearGradient,"
                      " RadialGradient, ConicGradient, DiamondGradient, ImagePattern.");
    }
  }
}

// Forward declarations for helper functions defined later in the file.
static std::optional<float> GetOptionalFloatAttribute(const DOMNode* node, const std::string& name,
                                                      PAGXDocument* doc);

static float GetFloatAttributeOrNaN(const DOMNode* node, const std::string& name,
                                    PAGXDocument* doc) {
  auto value = GetOptionalFloatAttribute(node, name, doc);
  return value.has_value() ? *value : NAN;
}

// Parses a dimension attribute that may contain a percentage suffix (e.g. "100" or "50%") and
// writes the result into the node's absolute and percent fields.
// - When the value ends with "%": sets *outPercent to the numeric part and *outAbsolute to NaN.
// - Otherwise: sets *outAbsolute to the numeric value and *outPercent to NaN.
// Inputs forbidden by the XSD DimensionType pattern "[0-9]*\.?[0-9]+%?" (leading whitespace,
// sign, hex prefix, non-finite, negative, whitespace around the "%") report an error and leave
// both outputs as NaN. Absent attributes also leave both outputs as NaN but do not report.
static void ReadDimension(const DOMNode* node, const std::string& name, float* outAbsolute,
                          float* outPercent, PAGXDocument* doc) {
  *outAbsolute = NAN;
  *outPercent = NAN;
  auto* str = node->findAttribute(name);
  if (str == nullptr || str->empty()) {
    return;
  }
  // Use the shared StringParser grammar so the XSD rules have a single implementation; a second
  // copy would let them drift apart. The importer only adds the diagnostic.
  if (!ParseDimension(*str, outAbsolute, outPercent)) {
    ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
  }
}

static Padding GetPaddingAttribute(const DOMNode* node, PAGXDocument* doc) {
  auto& str = GetAttribute(node, "padding");
  if (str.empty()) {
    return {};
  }
  auto count = ParseFloatList(str).size();
  if (count != 1 && count != 2 && count != 4) {
    ReportError(doc, node, "Invalid value '" + str + "' for 'padding' attribute.");
    return {};
  }
  return PaddingFromString(str);
}

static Layer* ParseLayer(const DOMNode* node, PAGXDocument* doc) {
  auto layer = makeNodeFromXML<Layer>(node, doc);
  if (!layer) {
    return nullptr;
  }
  layer->name = GetAttribute(node, "name");
  layer->visible = GetBoolAttribute(node, "visible", Default<Layer>().visible, doc);
  layer->alpha = GetFloatAttribute(node, "alpha", Default<Layer>().alpha, doc);
  layer->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  layer->x = GetFloatAttribute(node, "x", Default<Layer>().x, doc);
  layer->y = GetFloatAttribute(node, "y", Default<Layer>().y, doc);
  layer->z = GetFloatAttribute(node, "z", Default<Layer>().z, doc);
  layer->rotationX = GetFloatAttribute(node, "rotationX", Default<Layer>().rotationX, doc);
  layer->rotationY = GetFloatAttribute(node, "rotationY", Default<Layer>().rotationY, doc);
  layer->rotationZ = GetFloatAttribute(node, "rotationZ", Default<Layer>().rotationZ, doc);
  layer->scaleX = GetFloatAttribute(node, "scaleX", Default<Layer>().scaleX, doc);
  layer->scaleY = GetFloatAttribute(node, "scaleY", Default<Layer>().scaleY, doc);
  layer->scaleZ = GetFloatAttribute(node, "scaleZ", Default<Layer>().scaleZ, doc);
  layer->skewX = GetFloatAttribute(node, "skewX", Default<Layer>().skewX, doc);
  layer->skewY = GetFloatAttribute(node, "skewY", Default<Layer>().skewY, doc);
  layer->perspective = GetFloatAttribute(node, "perspective", Default<Layer>().perspective, doc);
  // Rotation and scale accept any finite value; NaN / inf cannot compose into a transform.
  if (!std::isfinite(layer->rotationX) || !std::isfinite(layer->rotationY) ||
      !std::isfinite(layer->rotationZ)) {
    ReportError(doc, node, "Rotation attributes must be finite numbers.");
    layer->rotationX = Default<Layer>().rotationX;
    layer->rotationY = Default<Layer>().rotationY;
    layer->rotationZ = Default<Layer>().rotationZ;
  }
  if (!std::isfinite(layer->scaleX) || !std::isfinite(layer->scaleY) ||
      !std::isfinite(layer->scaleZ)) {
    ReportError(doc, node, "Scale attributes must be finite numbers.");
    layer->scaleX = Default<Layer>().scaleX;
    layer->scaleY = Default<Layer>().scaleY;
    layer->scaleZ = Default<Layer>().scaleZ;
  }
  // A skew of exactly +/-90 degrees has no finite tangent and a negative viewing distance is not a
  // projection, so both are rejected here instead of silently rendering a fallback transform.
  if (!std::isfinite(layer->skewX) || std::abs(layer->skewX) >= 90.0f) {
    ReportError(doc, node, "'skewX' must be within (-90, 90) degrees.");
    layer->skewX = Default<Layer>().skewX;
  }
  if (!std::isfinite(layer->skewY) || std::abs(layer->skewY) >= 90.0f) {
    ReportError(doc, node, "'skewY' must be within (-90, 90) degrees.");
    layer->skewY = Default<Layer>().skewY;
  }
  if (!std::isfinite(layer->perspective) || layer->perspective < 0.0f) {
    ReportError(doc, node, "'perspective' must be zero or a positive distance.");
    layer->perspective = Default<Layer>().perspective;
  }
  ReadDimension(node, "width", &layer->width, &layer->percentWidth, doc);
  ReadDimension(node, "height", &layer->height, &layer->percentHeight, doc);
  layer->layout = GET_ENUM(node, "layout", "none", doc, LayoutMode);
  layer->gap = GetFloatAttribute(node, "gap", Default<Layer>().gap, doc);
  layer->flex = GetFloatAttribute(node, "flex", Default<Layer>().flex, doc);
  layer->padding = GetPaddingAttribute(node, doc);
  layer->alignment = GET_ENUM(node, "alignment", "stretch", doc, Alignment);
  layer->arrangement = GET_ENUM(node, "arrangement", "start", doc, Arrangement);
  layer->includeInLayout =
      GetBoolAttribute(node, "includeInLayout", Default<Layer>().includeInLayout, doc);
  layer->left = GetFloatAttributeOrNaN(node, "left", doc);
  layer->right = GetFloatAttributeOrNaN(node, "right", doc);
  layer->top = GetFloatAttributeOrNaN(node, "top", doc);
  layer->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  layer->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  layer->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  auto matrixStr = GetAttribute(node, "matrix");
  if (!matrixStr.empty()) {
    auto parsed = MatrixFromString(matrixStr);
    if (ParseFloatList(matrixStr).size() < 6) {
      ReportError(doc, node, "Invalid value '" + matrixStr + "' for 'matrix' attribute.");
    } else if (!IsFiniteMatrix(parsed)) {
      ReportError(doc, node, "'matrix' must contain finite values.");
    } else {
      layer->matrix = parsed;
    }
  }
  // "x,y" keeps the pivot in the layer plane; "x,y,z" moves it out of the plane for 3D transforms.
  auto anchorStr = GetAttribute(node, "anchor");
  if (!anchorStr.empty()) {
    std::vector<float> anchorValues = {};
    if (!ParseFiniteFloatList(anchorStr, &anchorValues) ||
        (anchorValues.size() != 2 && anchorValues.size() != 3)) {
      ReportError(doc, node, "Invalid anchor '" + anchorStr + "' (expected 'x,y' or 'x,y,z').");
    } else {
      layer->anchor = {anchorValues[0], anchorValues[1]};
      layer->anchorZ = (anchorValues.size() == 3) ? anchorValues[2] : 0.0f;
    }
  }
  auto matrix3DStr = GetAttribute(node, "matrix3D");
  if (!matrix3DStr.empty()) {
    auto floats = ParseFloatList(matrix3DStr);
    Matrix3D parsed = {};
    for (size_t i = 0; i < 16 && i < floats.size(); ++i) {
      parsed.values[i] = floats[i];
    }
    if (floats.size() != 16) {
      ReportError(doc, node, "Invalid 'matrix3D' value (expected 16 numbers).");
    } else if (!IsInvertibleMatrix3D(parsed)) {
      ReportError(doc, node, "'matrix3D' must be finite and invertible.");
    } else {
      layer->matrix3D = parsed;
    }
  }
  layer->preserve3D = GetBoolAttribute(node, "preserve3D", Default<Layer>().preserve3D, doc);
  layer->antiAlias = GetBoolAttribute(node, "antiAlias", Default<Layer>().antiAlias, doc);
  layer->groupOpacity = GetBoolAttribute(node, "groupOpacity", Default<Layer>().groupOpacity, doc);
  layer->passThroughBackground =
      GetBoolAttribute(node, "passThroughBackground", Default<Layer>().passThroughBackground, doc);
  auto scrollRectStr = GetAttribute(node, "scrollRect");
  if (!scrollRectStr.empty()) {
    layer->scrollRect = GetRectAttribute(node, "scrollRect", {}, doc);
    layer->hasScrollRect = true;
  }
  layer->clipToBounds = GetBoolAttribute(node, "clipToBounds", Default<Layer>().clipToBounds, doc);

  auto maskAttr = GetAttribute(node, "mask");
  if (!maskAttr.empty() && maskAttr[0] == '@') {
    layer->mask = doc->findNode<Layer>(maskAttr.substr(1));
    if (!layer->mask) {
      // The mask layer is often a later-parsed descendant of this layer (the HTML importer
      // attaches the rebuilt mask as an invisible child), so its id is not yet in nodeMap. Defer
      // resolution to ResolvePendingMasks after the full tree is parsed instead of erroring now.
      gPendingMaskRefs.push_back({layer, maskAttr.substr(1), node});
    }
  }
  layer->maskType = GET_ENUM(node, "maskType", "alpha", doc, MaskType);

  auto compositionAttr = GetAttribute(node, "composition");
  if (!compositionAttr.empty() && compositionAttr[0] == '@') {
    // Reference resolution is reported once by ValidateLayerSources after the whole tree is
    // parsed, when all composition ids are known. Reporting here would duplicate that diagnostic.
    layer->composition = doc->findNode<Composition>(compositionAttr.substr(1));
  } else if (!compositionAttr.empty()) {
    layer->compositionFilePath = compositionAttr;
  }
  layer->timelines.clear();
  layer->vmContext = GetAttribute(node, "vmContext");

  // Build directive attributes.
  layer->importDirective.source = GetAttribute(node, "import");
  layer->importDirective.format = GetAttribute(node, "importFormat");

  auto child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    // Legacy format: support container nodes for backward compatibility.
    if (current->name == "contents") {
      ParseContents(current.get(), layer, doc);
      continue;
    }
    if (current->name == "styles") {
      ParseStyles(current.get(), layer, doc);
      continue;
    }
    if (current->name == "filters") {
      ParseFilters(current.get(), layer, doc);
      continue;
    }
    // New format: direct child elements without container nodes.
    if (current->name == "Layer") {
      auto childLayer = ParseLayer(current.get(), doc);
      if (childLayer) {
        layer->children.push_back(childLayer);
      }
      continue;
    }
    if (current->name == "Timelines") {
      ParseLayerTimelines(current.get(), layer, doc);
      continue;
    }
    if (current->name == "svg") {
      // Inline SVG: serialize the entire <svg> node (including children) as raw XML text.
      if (!layer->importDirective.content.empty()) {
        ReportError(doc, current.get(),
                    "Multiple inline <svg> elements in the same Layer. Only the last one is kept.");
      }
      std::string svgText;
      SerializeDOMNode(current.get(), svgText);
      layer->importDirective.content = std::move(svgText);
      continue;
    }
    // Legacy text-box descriptor: external exporters emit the box properties as a sibling
    // <TextLayout/> right after the <Text> it belongs to. Convert it before the generic element
    // lookup rejects it.
    if (current->name == "TextLayout") {
      ConvertSiblingTextLayoutToTextBox(current.get(), layer->contents, "Layer", doc);
      continue;
    }
    // Try to parse as VectorElement.
    auto element = ParseElement(current.get(), doc);
    if (element) {
      layer->contents.push_back(element);
      continue;
    }
    // Try to parse as LayerStyle.
    auto style = ParseLayerStyle(current.get(), doc);
    if (style) {
      layer->styles.push_back(style);
      continue;
    }
    // Try to parse as LayerFilter.
    auto filter = ParseLayerFilter(current.get(), doc);
    if (filter) {
      layer->filters.push_back(filter);
      continue;
    }
    // Unknown node type - report error.
    ReportError(doc, current.get(),
                "Element '" + current->name +
                    "' is not allowed in 'Layer'."
                    " Expected: Layer, Group, Rectangle, Ellipse, Polystar,"
                    " Path, Text, Fill, Stroke, TrimPath, RoundCorner,"
                    " MergePath, TextModifier, TextPath, TextBox, Repeater,"
                    " DropShadowStyle, InnerShadowStyle, BackgroundBlurStyle, NoiseStyle,"
                    " GlassStyle,"
                    " BlurFilter, DropShadowFilter, InnerShadowFilter,"
                    " BlendFilter, ColorMatrixFilter, NoiseFilter, TextureFilter.");
  }

  return layer;
}

static void ParseContents(const DOMNode* node, Layer* layer, PAGXDocument* doc) {
  auto child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    // Legacy text-box descriptor, same conversion as in ParseLayer.
    if (current->name == "TextLayout") {
      ConvertSiblingTextLayoutToTextBox(current.get(), layer->contents, "Layer", doc);
      continue;
    }
    auto element = ParseElement(current.get(), doc);
    if (element) {
      layer->contents.push_back(element);
    } else {
      ReportError(doc, current.get(),
                  "Element '" + current->name +
                      "' is not allowed in 'contents'."
                      " Expected: Group, Rectangle, Ellipse, Polystar,"
                      " Path, Text, Fill, Stroke, TrimPath, RoundCorner,"
                      " MergePath, TextModifier, TextPath, TextBox, Repeater.");
    }
  }
}

static void ParseStyles(const DOMNode* node, Layer* layer, PAGXDocument* doc) {
  auto child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    auto style = ParseLayerStyle(current.get(), doc);
    if (style) {
      layer->styles.push_back(style);
    } else {
      ReportError(doc, current.get(),
                  "Element '" + current->name +
                      "' is not allowed in 'styles'."
                      " Expected: DropShadowStyle, InnerShadowStyle,"
                      " BackgroundBlurStyle, NoiseStyle, GlassStyle.");
    }
  }
}

static void ParseFilters(const DOMNode* node, Layer* layer, PAGXDocument* doc) {
  auto child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    auto filter = ParseLayerFilter(current.get(), doc);
    if (filter) {
      layer->filters.push_back(filter);
    } else {
      ReportError(doc, current.get(),
                  "Element '" + current->name +
                      "' is not allowed in 'filters'."
                      " Expected: BlurFilter, DropShadowFilter,"
                      " InnerShadowFilter, BlendFilter, ColorMatrixFilter, NoiseFilter,"
                      " TextureFilter.");
    }
  }
}

static void ParseLayerTimelines(const DOMNode* node, Layer* layer, PAGXDocument* doc) {
  auto child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    if (current->name == "Animation") {
      auto refAttr = GetAttribute(current.get(), "ref");
      if (refAttr.empty() || refAttr[0] != '@') {
        ReportError(doc, current.get(),
                    "Timelines/Animation requires 'ref' attribute starting with '@'.");
        continue;
      }
      auto driver = std::make_unique<AnimationTimeline>();
      driver->animationId = refAttr.substr(1);
      driver->playing = GetBoolAttribute(current.get(), "playing", true, doc);
      driver->evaluationOffset = GetInt64Attribute(current.get(), "evaluationOffset", 0, doc);
      layer->timelines.push_back(std::move(driver));
    } else if (current->name == "StateMachine") {
      auto refAttr = GetAttribute(current.get(), "ref");
      if (refAttr.empty() || refAttr[0] != '@') {
        ReportError(doc, current.get(),
                    "Timelines/StateMachine requires 'ref' attribute starting with '@'.");
        continue;
      }
      auto driver = std::make_unique<StateMachineTimeline>();
      driver->stateMachineId = refAttr.substr(1);
      layer->timelines.push_back(std::move(driver));
    } else {
      ReportError(doc, current.get(),
                  "Element '" + current->name +
                      "' is not allowed in 'Timelines'."
                      " Expected: Animation or StateMachine.");
    }
  }
}

static Element* ParseElement(const DOMNode* node, PAGXDocument* doc) {
  if (node->name == "Rectangle") {
    return ParseRectangle(node, doc);
  }
  if (node->name == "Ellipse") {
    return ParseEllipse(node, doc);
  }
  if (node->name == "Polystar") {
    return ParsePolystar(node, doc);
  }
  if (node->name == "Path") {
    return ParsePath(node, doc);
  }
  if (node->name == "Text") {
    return ParseText(node, doc);
  }
  if (node->name == "Fill") {
    return ParseFill(node, doc);
  }
  if (node->name == "Stroke") {
    return ParseStroke(node, doc);
  }
  if (node->name == "TrimPath") {
    return ParseTrimPath(node, doc);
  }
  if (node->name == "RoundCorner") {
    return ParseRoundCorner(node, doc);
  }
  if (node->name == "MergePath") {
    return ParseMergePath(node, doc);
  }
  if (node->name == "TextModifier") {
    return ParseTextModifier(node, doc);
  }
  if (node->name == "TextPath") {
    return ParseTextPath(node, doc);
  }
  if (node->name == "TextBox") {
    return ParseTextBox(node, doc);
  }
  if (node->name == "Repeater") {
    return ParseRepeater(node, doc);
  }
  if (node->name == "Group") {
    return ParseGroup(node, doc);
  }
  return nullptr;
}

static ColorSource* ParseColorSource(const DOMNode* node, PAGXDocument* doc) {
  if (node->name == "SolidColor") {
    return ParseSolidColor(node, doc);
  }
  if (node->name == "LinearGradient") {
    return ParseLinearGradient(node, doc);
  }
  if (node->name == "RadialGradient") {
    return ParseRadialGradient(node, doc);
  }
  if (node->name == "ConicGradient") {
    return ParseConicGradient(node, doc);
  }
  if (node->name == "DiamondGradient") {
    return ParseDiamondGradient(node, doc);
  }
  if (node->name == "ImagePattern") {
    return ParseImagePattern(node, doc);
  }
  return nullptr;
}

static LayerStyle* ParseLayerStyle(const DOMNode* node, PAGXDocument* doc) {
  if (node->name == "DropShadowStyle") {
    return ParseDropShadowStyle(node, doc);
  }
  if (node->name == "InnerShadowStyle") {
    return ParseInnerShadowStyle(node, doc);
  }
  if (node->name == "BackgroundBlurStyle") {
    return ParseBackgroundBlurStyle(node, doc);
  }
  if (node->name == "NoiseStyle") {
    return ParseNoiseStyle(node, doc);
  }
  if (node->name == "GlassStyle") {
    return ParseGlassStyle(node, doc);
  }
  return nullptr;
}

static LayerFilter* ParseLayerFilter(const DOMNode* node, PAGXDocument* doc) {
  if (node->name == "BlurFilter") {
    return ParseBlurFilter(node, doc);
  }
  if (node->name == "DropShadowFilter") {
    return ParseDropShadowFilter(node, doc);
  }
  if (node->name == "InnerShadowFilter") {
    return ParseInnerShadowFilter(node, doc);
  }
  if (node->name == "BlendFilter") {
    return ParseBlendFilter(node, doc);
  }
  if (node->name == "ColorMatrixFilter") {
    return ParseColorMatrixFilter(node, doc);
  }
  if (node->name == "NoiseFilter") {
    return ParseNoiseFilter(node, doc);
  }
  if (node->name == "TextureFilter") {
    return ParseTextureFilter(node, doc);
  }
  return nullptr;
}

//==============================================================================
// Geometry element parsing
//==============================================================================

static Rectangle* ParseRectangle(const DOMNode* node, PAGXDocument* doc) {
  auto rect = makeNodeFromXML<Rectangle>(node, doc);
  if (!rect) {
    return nullptr;
  }
  rect->size = GetSizeAttribute(node, "size", {0, 0}, doc);
  rect->position = GetPointAttribute(node, "position", Default<Rectangle>().position, doc);
  rect->roundness = GetFloatAttribute(node, "roundness", Default<Rectangle>().roundness, doc);
  rect->reversed = GetBoolAttribute(node, "reversed", Default<Rectangle>().reversed, doc);
  rect->left = GetFloatAttributeOrNaN(node, "left", doc);
  rect->right = GetFloatAttributeOrNaN(node, "right", doc);
  rect->top = GetFloatAttributeOrNaN(node, "top", doc);
  rect->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  rect->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  rect->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  ReadDimension(node, "width", &rect->width, &rect->percentWidth, doc);
  ReadDimension(node, "height", &rect->height, &rect->percentHeight, doc);
  return rect;
}

static Ellipse* ParseEllipse(const DOMNode* node, PAGXDocument* doc) {
  auto ellipse = makeNodeFromXML<Ellipse>(node, doc);
  if (!ellipse) {
    return nullptr;
  }
  ellipse->size = GetSizeAttribute(node, "size", {0, 0}, doc);
  ellipse->position = GetPointAttribute(node, "position", Default<Ellipse>().position, doc);
  ellipse->reversed = GetBoolAttribute(node, "reversed", Default<Ellipse>().reversed, doc);
  ellipse->left = GetFloatAttributeOrNaN(node, "left", doc);
  ellipse->right = GetFloatAttributeOrNaN(node, "right", doc);
  ellipse->top = GetFloatAttributeOrNaN(node, "top", doc);
  ellipse->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  ellipse->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  ellipse->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  ReadDimension(node, "width", &ellipse->width, &ellipse->percentWidth, doc);
  ReadDimension(node, "height", &ellipse->height, &ellipse->percentHeight, doc);
  return ellipse;
}

static Polystar* ParsePolystar(const DOMNode* node, PAGXDocument* doc) {
  auto polystar = makeNodeFromXML<Polystar>(node, doc);
  if (!polystar) {
    return nullptr;
  }
  polystar->type = GET_ENUM(node, "type", "star", doc, PolystarType);
  polystar->pointCount = GetFloatAttribute(node, "pointCount", Default<Polystar>().pointCount, doc);
  polystar->outerRadius =
      GetFloatAttribute(node, "outerRadius", Default<Polystar>().outerRadius, doc);
  polystar->innerRadius =
      GetFloatAttribute(node, "innerRadius", Default<Polystar>().innerRadius, doc);
  polystar->rotation = GetFloatAttribute(node, "rotation", Default<Polystar>().rotation, doc);
  polystar->outerRoundness =
      GetFloatAttribute(node, "outerRoundness", Default<Polystar>().outerRoundness, doc);
  polystar->innerRoundness =
      GetFloatAttribute(node, "innerRoundness", Default<Polystar>().innerRoundness, doc);
  polystar->reversed = GetBoolAttribute(node, "reversed", Default<Polystar>().reversed, doc);
  polystar->position = GetPointAttribute(node, "position", Default<Polystar>().position, doc);
  polystar->left = GetFloatAttributeOrNaN(node, "left", doc);
  polystar->right = GetFloatAttributeOrNaN(node, "right", doc);
  polystar->top = GetFloatAttributeOrNaN(node, "top", doc);
  polystar->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  polystar->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  polystar->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  ReadDimension(node, "width", &polystar->width, &polystar->percentWidth, doc);
  ReadDimension(node, "height", &polystar->height, &polystar->percentHeight, doc);
  return polystar;
}

static Path* ParsePath(const DOMNode* node, PAGXDocument* doc) {
  auto path = makeNodeFromXML<Path>(node, doc);
  if (!path) {
    return nullptr;
  }
  auto dataAttr = GetAttribute(node, "data");
  if (!dataAttr.empty()) {
    if (dataAttr[0] == '@') {
      // Reference to PathData resource
      path->data = doc->findNode<PathData>(dataAttr.substr(1));
      if (!path->data) {
        ReportError(doc, node, "Resource '" + dataAttr + "' not found for 'data' attribute.");
      }
    } else {
      // Inline path data. PathDataFromSVGString returns a default-constructed node, so restore the
      // source span after the whole-object assignment instead of setting it beforehand.
      path->data = doc->makeNode<PathData>();
      *path->data = PathDataFromSVGString(dataAttr);
      path->data->sourceLine = node->line;
      path->data->endLine = node->endLine;
    }
  }
  path->reversed = GetBoolAttribute(node, "reversed", Default<Path>().reversed, doc);
  path->position = GetPointAttribute(node, "position", Default<Path>().position, doc);
  path->left = GetFloatAttributeOrNaN(node, "left", doc);
  path->right = GetFloatAttributeOrNaN(node, "right", doc);
  path->top = GetFloatAttributeOrNaN(node, "top", doc);
  path->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  path->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  path->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  ReadDimension(node, "width", &path->width, &path->percentWidth, doc);
  ReadDimension(node, "height", &path->height, &path->percentHeight, doc);
  return path;
}

static Text* ParseText(const DOMNode* node, PAGXDocument* doc) {
  auto text = makeNodeFromXML<Text>(node, doc);
  if (!text) {
    return nullptr;
  }
  // Parse text content from attribute first, then fallback to text child node
  auto textAttr = GetAttribute(node, "text");
  if (!textAttr.empty()) {
    text->text = textAttr;
  } else {
    auto textChild = node->firstChild;
    while (textChild) {
      if (textChild->type == DOMNodeType::Text) {
        text->text = textChild->name;
        break;
      }
      textChild = textChild->nextSibling;
    }
  }
  text->position = GetPointAttribute(node, "position", Default<Text>().position, doc);
  text->fontFamily = GetAttribute(node, "fontFamily");
  text->fontStyle = GetAttribute(node, "fontStyle");
  text->fontSize = GetFloatAttribute(node, "fontSize", Default<Text>().fontSize, doc);
  text->letterSpacing =
      GetFloatAttribute(node, "letterSpacing", Default<Text>().letterSpacing, doc);
  text->fauxBold = GetBoolAttribute(node, "fauxBold", Default<Text>().fauxBold, doc);
  text->fauxItalic = GetBoolAttribute(node, "fauxItalic", Default<Text>().fauxItalic, doc);
  text->textAnchor = GET_ENUM(node, "textAnchor", "start", doc, TextAnchor);
  text->baseline = GET_ENUM(node, "baseline", "lineBox", doc, TextBaseline);

  // Parse GlyphRun children for precomposition mode
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "GlyphRun") {
        auto glyphRun = ParseGlyphRun(child.get(), doc);
        if (glyphRun) {
          text->glyphRuns.push_back(glyphRun);
        }
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name + "' is not allowed in 'Text'. Expected: GlyphRun.");
      }
    }
    child = child->nextSibling;
  }

  text->left = GetFloatAttributeOrNaN(node, "left", doc);
  text->right = GetFloatAttributeOrNaN(node, "right", doc);
  text->top = GetFloatAttributeOrNaN(node, "top", doc);
  text->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  text->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  text->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  ReadDimension(node, "width", &text->width, &text->percentWidth, doc);
  ReadDimension(node, "height", &text->height, &text->percentHeight, doc);
  return text;
}

//==============================================================================
// Painter parsing
//==============================================================================

static ColorSource* ParseColorAttr(const std::string& colorAttr, PAGXDocument* doc,
                                   const DOMNode* node) {
  if (colorAttr.empty()) {
    return nullptr;
  }
  if (colorAttr[0] == '@') {
    auto result = doc->findNode<ColorSource>(colorAttr.substr(1));
    if (!result) {
      ReportError(doc, node, "Resource '" + colorAttr + "' not found for 'color' attribute.");
    }
    return result;
  }
  auto solidColor = doc->makeNode<SolidColor>();
  solidColor->color = GetColorAttribute(node, "color", doc);
  return solidColor;
}

static ColorSource* ParseChildColorSource(const DOMNode* node, PAGXDocument* doc) {
  ColorSource* result = nullptr;
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      auto colorSource = ParseColorSource(child.get(), doc);
      if (colorSource) {
        result = colorSource;
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name + "' is not allowed in '" + node->name +
                        "'. Expected: SolidColor, LinearGradient,"
                        " RadialGradient, ConicGradient,"
                        " DiamondGradient, ImagePattern.");
      }
    }
    child = child->nextSibling;
  }
  return result;
}

static Fill* ParseFill(const DOMNode* node, PAGXDocument* doc) {
  auto fill = makeNodeFromXML<Fill>(node, doc);
  if (!fill) {
    return nullptr;
  }
  // Child ColorSource takes precedence over the color attribute. Parse the child first so the
  // attribute-built SolidColor is not created and orphaned in the document's node list when a
  // child is present.
  auto childColor = ParseChildColorSource(node, doc);
  if (childColor) {
    fill->color = childColor;
  } else {
    fill->color = ParseColorAttr(GetAttribute(node, "color"), doc, node);
  }
  fill->alpha = GetFloatAttribute(node, "alpha", Default<Fill>().alpha, doc);
  fill->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  fill->fillRule = GET_ENUM(node, "fillRule", "winding", doc, FillRule);
  fill->placement = GET_ENUM(node, "placement", "background", doc, LayerPlacement);
  return fill;
}

static Stroke* ParseStroke(const DOMNode* node, PAGXDocument* doc) {
  auto stroke = makeNodeFromXML<Stroke>(node, doc);
  if (!stroke) {
    return nullptr;
  }
  // Child ColorSource takes precedence over the color attribute. Parse the child first so the
  // attribute-built SolidColor is not created and orphaned in the document's node list when a
  // child is present.
  auto childColor = ParseChildColorSource(node, doc);
  if (childColor) {
    stroke->color = childColor;
  } else {
    stroke->color = ParseColorAttr(GetAttribute(node, "color"), doc, node);
  }
  stroke->width = GetFloatAttribute(node, "width", Default<Stroke>().width, doc);
  stroke->alpha = GetFloatAttribute(node, "alpha", Default<Stroke>().alpha, doc);
  stroke->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  stroke->cap = GET_ENUM(node, "cap", "butt", doc, LineCap);
  stroke->join = GET_ENUM(node, "join", "miter", doc, LineJoin);
  stroke->miterLimit = GetFloatAttribute(node, "miterLimit", Default<Stroke>().miterLimit, doc);
  auto dashesStr = GetAttribute(node, "dashes");
  if (!dashesStr.empty()) {
    stroke->dashes = ParseFloatList(dashesStr);
  }
  stroke->dashOffset = GetFloatAttribute(node, "dashOffset", Default<Stroke>().dashOffset, doc);
  stroke->dashAdaptive =
      GetBoolAttribute(node, "dashAdaptive", Default<Stroke>().dashAdaptive, doc);
  stroke->align = GET_ENUM(node, "align", "center", doc, StrokeAlign);
  stroke->placement = GET_ENUM(node, "placement", "background", doc, LayerPlacement);
  return stroke;
}

//==============================================================================
// Modifier parsing
//==============================================================================

static TrimPath* ParseTrimPath(const DOMNode* node, PAGXDocument* doc) {
  auto trim = makeNodeFromXML<TrimPath>(node, doc);
  if (!trim) {
    return nullptr;
  }
  trim->start = GetFloatAttribute(node, "start", Default<TrimPath>().start, doc);
  trim->end = GetFloatAttribute(node, "end", Default<TrimPath>().end, doc);
  trim->offset = GetFloatAttribute(node, "offset", Default<TrimPath>().offset, doc);
  trim->type = GET_ENUM(node, "type", "separate", doc, TrimType);
  return trim;
}

static RoundCorner* ParseRoundCorner(const DOMNode* node, PAGXDocument* doc) {
  auto round = makeNodeFromXML<RoundCorner>(node, doc);
  if (!round) {
    return nullptr;
  }
  round->radius = GetFloatAttribute(node, "radius", Default<RoundCorner>().radius, doc);
  return round;
}

static MergePath* ParseMergePath(const DOMNode* node, PAGXDocument* doc) {
  auto merge = makeNodeFromXML<MergePath>(node, doc);
  if (!merge) {
    return nullptr;
  }
  merge->mode = GET_ENUM(node, "mode", "append", doc, MergePathMode);
  return merge;
}

static TextModifier* ParseTextModifier(const DOMNode* node, PAGXDocument* doc) {
  auto modifier = makeNodeFromXML<TextModifier>(node, doc);
  if (!modifier) {
    return nullptr;
  }
  modifier->anchor = GetPointAttribute(node, "anchor", Default<TextModifier>().anchor, doc);
  modifier->position = GetPointAttribute(node, "position", Default<TextModifier>().position, doc);
  modifier->rotation = GetFloatAttribute(node, "rotation", Default<TextModifier>().rotation, doc);
  modifier->scale = GetPointAttribute(node, "scale", Default<TextModifier>().scale, doc);
  modifier->skew = GetFloatAttribute(node, "skew", Default<TextModifier>().skew, doc);
  modifier->skewAxis = GetFloatAttribute(node, "skewAxis", Default<TextModifier>().skewAxis, doc);
  modifier->alpha = GetFloatAttribute(node, "alpha", Default<TextModifier>().alpha, doc);
  auto fillColorAttr = GetAttribute(node, "fillColor");
  if (!fillColorAttr.empty()) {
    modifier->fillColor = GetColorAttribute(node, "fillColor", doc);
  }
  auto strokeColorAttr = GetAttribute(node, "strokeColor");
  if (!strokeColorAttr.empty()) {
    modifier->strokeColor = GetColorAttribute(node, "strokeColor", doc);
  }
  auto strokeWidthAttr = GetAttribute(node, "strokeWidth");
  if (!strokeWidthAttr.empty()) {
    modifier->strokeWidth = GetFloatAttribute(node, "strokeWidth", 0, doc);
  }

  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "RangeSelector") {
        auto selector = ParseRangeSelector(child.get(), doc);
        if (selector) {
          modifier->selectors.push_back(selector);
        }
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name +
                        "' is not allowed in 'TextModifier'."
                        " Expected: RangeSelector.");
      }
    }
    child = child->nextSibling;
  }

  return modifier;
}

static TextPath* ParseTextPath(const DOMNode* node, PAGXDocument* doc) {
  auto textPath = makeNodeFromXML<TextPath>(node, doc);
  if (!textPath) {
    return nullptr;
  }
  auto pathAttr = GetAttribute(node, "path");
  if (!pathAttr.empty()) {
    if (pathAttr[0] == '@') {
      // Reference to PathData resource
      textPath->path = doc->findNode<PathData>(pathAttr.substr(1));
      if (!textPath->path) {
        ReportError(doc, node, "Resource '" + pathAttr + "' not found for 'path' attribute.");
      }
    } else {
      // Inline path data
      textPath->path = doc->makeNode<PathData>();
      *textPath->path = PathDataFromSVGString(pathAttr);
      textPath->path->sourceLine = node->line;
      textPath->path->endLine = node->endLine;
    }
  }
  textPath->baselineOrigin =
      GetPointAttribute(node, "baselineOrigin", Default<TextPath>().baselineOrigin, doc);
  textPath->baselineAngle =
      GetFloatAttribute(node, "baselineAngle", Default<TextPath>().baselineAngle, doc);
  textPath->firstMargin =
      GetFloatAttribute(node, "firstMargin", Default<TextPath>().firstMargin, doc);
  textPath->lastMargin = GetFloatAttribute(node, "lastMargin", Default<TextPath>().lastMargin, doc);
  textPath->perpendicular =
      GetBoolAttribute(node, "perpendicular", Default<TextPath>().perpendicular, doc);
  textPath->reversed = GetBoolAttribute(node, "reversed", Default<TextPath>().reversed, doc);
  textPath->forceAlignment =
      GetBoolAttribute(node, "forceAlignment", Default<TextPath>().forceAlignment, doc);
  textPath->left = GetFloatAttributeOrNaN(node, "left", doc);
  textPath->right = GetFloatAttributeOrNaN(node, "right", doc);
  textPath->top = GetFloatAttributeOrNaN(node, "top", doc);
  textPath->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  textPath->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  textPath->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  ReadDimension(node, "width", &textPath->width, &textPath->percentWidth, doc);
  ReadDimension(node, "height", &textPath->height, &textPath->percentHeight, doc);
  return textPath;
}

static TextBox* ParseTextBox(const DOMNode* node, PAGXDocument* doc) {
  auto textBox = makeNodeFromXML<TextBox>(node, doc);
  if (!textBox) {
    return nullptr;
  }
  // Group properties
  textBox->anchor = GetPointAttribute(node, "anchor", Default<TextBox>().anchor, doc);
  textBox->position = GetPointAttribute(node, "position", Default<TextBox>().position, doc);
  textBox->rotation = GetFloatAttribute(node, "rotation", Default<TextBox>().rotation, doc);
  textBox->scale = GetPointAttribute(node, "scale", Default<TextBox>().scale, doc);
  textBox->skew = GetFloatAttribute(node, "skew", Default<TextBox>().skew, doc);
  textBox->skewAxis = GetFloatAttribute(node, "skewAxis", Default<TextBox>().skewAxis, doc);
  textBox->alpha = GetFloatAttribute(node, "alpha", Default<TextBox>().alpha, doc);
  ReadDimension(node, "width", &textBox->width, &textBox->percentWidth, doc);
  ReadDimension(node, "height", &textBox->height, &textBox->percentHeight, doc);
  textBox->padding = GetPaddingAttribute(node, doc);
  // TextBox typography properties
  textBox->textAlign = GET_ENUM(node, "textAlign", "start", doc, TextAlign);
  textBox->paragraphAlign = GET_ENUM(node, "paragraphAlign", "near", doc, ParagraphAlign);
  textBox->writingMode = GET_ENUM(node, "writingMode", "horizontal", doc, WritingMode);
  textBox->lineHeight = GetFloatAttribute(node, "lineHeight", Default<TextBox>().lineHeight, doc);
  textBox->wordWrap = GetBoolAttribute(node, "wordWrap", Default<TextBox>().wordWrap, doc);
  textBox->overflow = GET_ENUM(node, "overflow", "visible", doc, Overflow);
  // Constraint properties
  textBox->left = GetFloatAttributeOrNaN(node, "left", doc);
  textBox->right = GetFloatAttributeOrNaN(node, "right", doc);
  textBox->top = GetFloatAttributeOrNaN(node, "top", doc);
  textBox->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  textBox->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  textBox->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);
  // Child elements
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      auto element = ParseElement(child.get(), doc);
      if (element) {
        textBox->elements.push_back(element);
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name +
                        "' is not allowed in 'TextBox'."
                        " Expected: Rectangle, Ellipse, Polystar, Path,"
                        " Text, Fill, Stroke, TrimPath, RoundCorner,"
                        " MergePath, TextModifier, TextPath,"
                        " Repeater, Group.");
      }
    }
    child = child->nextSibling;
  }
  return textBox;
}

static void ConvertSiblingTextLayoutToTextBox(const DOMNode* node, std::vector<Element*>& contents,
                                              const std::string& containerName, PAGXDocument* doc) {
  // <TextLayout/> is not part of the schema: some external exporters emit it as a sibling right
  // after the <Text> it describes, carrying the box properties (width, textAlign, lineHeight...)
  // the schema expects on a <TextBox>. Re-parse the descriptor as a TextBox (self-closing, so no
  // child elements) and wrap the preceding Text in it, which preserves the exported layout
  // instead of dropping it with an error. Works for both Layer contents and Group elements —
  // external exporters group Texts just as often as they layer them.
  if (contents.empty() || contents.back()->nodeType() != NodeType::Text) {
    ReportError(doc, node,
                "Element 'TextLayout' is not allowed in '" + containerName +
                    "'. It is a legacy text-box descriptor and must directly follow a 'Text'"
                    " element.");
    return;
  }
  auto* textBox = ParseTextBox(node, doc);
  if (textBox == nullptr) {
    return;
  }
  textBox->elements.push_back(static_cast<Text*>(contents.back()));
  contents.back() = textBox;
}

static Repeater* ParseRepeater(const DOMNode* node, PAGXDocument* doc) {
  auto repeater = makeNodeFromXML<Repeater>(node, doc);
  if (!repeater) {
    return nullptr;
  }
  repeater->copies = GetFloatAttribute(node, "copies", Default<Repeater>().copies, doc);
  repeater->offset = GetFloatAttribute(node, "offset", Default<Repeater>().offset, doc);
  repeater->order = GET_ENUM(node, "order", "belowOriginal", doc, RepeaterOrder);
  repeater->anchor = GetPointAttribute(node, "anchor", Default<Repeater>().anchor, doc);
  repeater->position = GetPointAttribute(node, "position", Default<Repeater>().position, doc);
  repeater->rotation = GetFloatAttribute(node, "rotation", Default<Repeater>().rotation, doc);
  repeater->scale = GetPointAttribute(node, "scale", Default<Repeater>().scale, doc);
  repeater->startAlpha = GetFloatAttribute(node, "startAlpha", Default<Repeater>().startAlpha, doc);
  repeater->endAlpha = GetFloatAttribute(node, "endAlpha", Default<Repeater>().endAlpha, doc);
  return repeater;
}

static Group* ParseGroup(const DOMNode* node, PAGXDocument* doc) {
  auto group = makeNodeFromXML<Group>(node, doc);
  if (!group) {
    return nullptr;
  }
  group->anchor = GetPointAttribute(node, "anchor", Default<Group>().anchor, doc);
  group->position = GetPointAttribute(node, "position", Default<Group>().position, doc);
  group->rotation = GetFloatAttribute(node, "rotation", Default<Group>().rotation, doc);
  group->scale = GetPointAttribute(node, "scale", Default<Group>().scale, doc);
  group->skew = GetFloatAttribute(node, "skew", Default<Group>().skew, doc);
  group->skewAxis = GetFloatAttribute(node, "skewAxis", Default<Group>().skewAxis, doc);
  group->alpha = GetFloatAttribute(node, "alpha", Default<Group>().alpha, doc);
  ReadDimension(node, "width", &group->width, &group->percentWidth, doc);
  ReadDimension(node, "height", &group->height, &group->percentHeight, doc);
  group->padding = GetPaddingAttribute(node, doc);
  group->left = GetFloatAttributeOrNaN(node, "left", doc);
  group->right = GetFloatAttributeOrNaN(node, "right", doc);
  group->top = GetFloatAttributeOrNaN(node, "top", doc);
  group->bottom = GetFloatAttributeOrNaN(node, "bottom", doc);
  group->centerX = GetFloatAttributeOrNaN(node, "centerX", doc);
  group->centerY = GetFloatAttributeOrNaN(node, "centerY", doc);

  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      // Legacy text-box descriptor, same conversion as in ParseLayer/ParseContents: a
      // <TextLayout/> sibling right after a <Text> inside the Group becomes the TextBox
      // wrapping that Text.
      if (child->name == "TextLayout") {
        ConvertSiblingTextLayoutToTextBox(child.get(), group->elements, "Group", doc);
        child = child->nextSibling;
        continue;
      }
      auto element = ParseElement(child.get(), doc);
      if (element) {
        group->elements.push_back(element);
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name +
                        "' is not allowed in 'Group'."
                        " Expected: Rectangle, Ellipse, Polystar, Path,"
                        " Text, Fill, Stroke, TrimPath, RoundCorner,"
                        " MergePath, TextModifier, TextPath, TextBox,"
                        " Repeater, Group.");
      }
    }
    child = child->nextSibling;
  }

  return group;
}

static RangeSelector* ParseRangeSelector(const DOMNode* node, PAGXDocument* doc) {
  auto selector = makeNodeFromXML<RangeSelector>(node, doc);
  if (!selector) {
    return nullptr;
  }
  selector->start = GetFloatAttribute(node, "start", Default<RangeSelector>().start, doc);
  selector->end = GetFloatAttribute(node, "end", Default<RangeSelector>().end, doc);
  selector->offset = GetFloatAttribute(node, "offset", Default<RangeSelector>().offset, doc);
  selector->unit = GET_ENUM(node, "unit", "percentage", doc, SelectorUnit);
  selector->shape = GET_ENUM(node, "shape", "square", doc, SelectorShape);
  selector->easeIn = GetFloatAttribute(node, "easeIn", Default<RangeSelector>().easeIn, doc);
  selector->easeOut = GetFloatAttribute(node, "easeOut", Default<RangeSelector>().easeOut, doc);
  selector->mode = GET_ENUM(node, "mode", "add", doc, SelectorMode);
  selector->weight = GetFloatAttribute(node, "weight", Default<RangeSelector>().weight, doc);
  selector->randomOrder =
      GetBoolAttribute(node, "randomOrder", Default<RangeSelector>().randomOrder, doc);
  selector->randomSeed =
      GetIntAttribute(node, "randomSeed", Default<RangeSelector>().randomSeed, doc);
  return selector;
}

//==============================================================================
// Color source parsing
//==============================================================================

static SolidColor* ParseSolidColor(const DOMNode* node, PAGXDocument* doc) {
  auto solid = makeNodeFromXML<SolidColor>(node, doc);
  if (!solid) {
    return nullptr;
  }
  auto colorStr = GetAttribute(node, "color");
  if (!colorStr.empty()) {
    solid->color = GetColorAttribute(node, "color", doc);
  } else {
    // Fallback to individual red/green/blue/alpha attributes
    solid->color.red = GetFloatAttribute(node, "red", 0, doc);
    solid->color.green = GetFloatAttribute(node, "green", 0, doc);
    solid->color.blue = GetFloatAttribute(node, "blue", 0, doc);
    solid->color.alpha = GetFloatAttribute(node, "alpha", 1, doc);
    solid->color.colorSpace = GET_ENUM(node, "colorSpace", "sRGB", doc, ColorSpace);
  }
  return solid;
}

static void ParseGradientCommon(const DOMNode* node, PAGXDocument* doc, Gradient* gradient) {
  auto matrixStr = GetAttribute(node, "matrix");
  if (!matrixStr.empty()) {
    if (ParseFloatList(matrixStr).size() < 6) {
      ReportError(doc, node, "Invalid value '" + matrixStr + "' for 'matrix' attribute.");
    } else {
      gradient->matrix = MatrixFromString(matrixStr);
    }
  }
  gradient->fitsToGeometry =
      GetBoolAttribute(node, "fitsToGeometry", Default<LinearGradient>().fitsToGeometry, doc);
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element && child->name == "ColorStop") {
      auto stop = ParseColorStop(child.get(), doc);
      if (stop) {
        gradient->colorStops.push_back(stop);
      }
    } else if (child->type == DOMNodeType::Element) {
      ReportError(doc, child.get(),
                  "Element '" + child->name + "' is not allowed in '" + node->name +
                      "'. Expected: ColorStop.");
    }
    child = child->nextSibling;
  }
}

static LinearGradient* ParseLinearGradient(const DOMNode* node, PAGXDocument* doc) {
  auto gradient = makeNodeFromXML<LinearGradient>(node, doc);
  if (!gradient) {
    return nullptr;
  }
  gradient->startPoint =
      GetPointAttribute(node, "startPoint", Default<LinearGradient>().startPoint, doc);
  gradient->endPoint = GetPointAttribute(node, "endPoint", Default<LinearGradient>().endPoint, doc);
  ParseGradientCommon(node, doc, gradient);
  return gradient;
}

static RadialGradient* ParseRadialGradient(const DOMNode* node, PAGXDocument* doc) {
  auto gradient = makeNodeFromXML<RadialGradient>(node, doc);
  if (!gradient) {
    return nullptr;
  }
  gradient->center = GetPointAttribute(node, "center", Default<RadialGradient>().center, doc);
  gradient->radius = GetFloatAttribute(node, "radius", Default<RadialGradient>().radius, doc);
  ParseGradientCommon(node, doc, gradient);
  return gradient;
}

static ConicGradient* ParseConicGradient(const DOMNode* node, PAGXDocument* doc) {
  auto gradient = makeNodeFromXML<ConicGradient>(node, doc);
  if (!gradient) {
    return nullptr;
  }
  gradient->center = GetPointAttribute(node, "center", Default<ConicGradient>().center, doc);
  gradient->startAngle =
      GetFloatAttribute(node, "startAngle", Default<ConicGradient>().startAngle, doc);
  gradient->endAngle = GetFloatAttribute(node, "endAngle", Default<ConicGradient>().endAngle, doc);
  ParseGradientCommon(node, doc, gradient);
  return gradient;
}

static DiamondGradient* ParseDiamondGradient(const DOMNode* node, PAGXDocument* doc) {
  auto gradient = makeNodeFromXML<DiamondGradient>(node, doc);
  if (!gradient) {
    return nullptr;
  }
  gradient->center = GetPointAttribute(node, "center", Default<DiamondGradient>().center, doc);
  gradient->radius = GetFloatAttribute(node, "radius", Default<DiamondGradient>().radius, doc);
  ParseGradientCommon(node, doc, gradient);
  return gradient;
}

static ImagePattern* ParseImagePattern(const DOMNode* node, PAGXDocument* doc) {
  auto pattern = makeNodeFromXML<ImagePattern>(node, doc);
  if (!pattern) {
    return nullptr;
  }
  const auto& imageAttr = GetAttribute(node, "image");
  if (!imageAttr.empty()) {
    if (imageAttr[0] == '@') {
      pattern->image = doc->findNode<Image>(imageAttr.substr(1));
      if (!pattern->image) {
        ReportError(doc, node, "Resource '" + imageAttr + "' not found for 'image' attribute.");
      }
    } else {
      // Inline image source (data URI or file path)
      pattern->image = doc->makeNode<Image>();
      auto data = DecodeBase64DataURI(imageAttr);
      if (data) {
        pattern->image->data = data;
      } else {
        pattern->image->filePath = imageAttr;
      }
    }
  }
  pattern->tileModeX = GET_ENUM(node, "tileModeX", "decal", doc, TileMode);
  pattern->tileModeY = GET_ENUM(node, "tileModeY", "decal", doc, TileMode);
  pattern->filterMode = GET_ENUM(node, "filterMode", "linear", doc, FilterMode);
  pattern->mipmapMode = GET_ENUM(node, "mipmapMode", "linear", doc, MipmapMode);
  pattern->scaleMode = GET_ENUM(node, "scaleMode", "letterBox", doc, ScaleMode);
  auto matrixStr = GetAttribute(node, "matrix");
  if (!matrixStr.empty()) {
    if (ParseFloatList(matrixStr).size() < 6) {
      ReportError(doc, node, "Invalid value '" + matrixStr + "' for 'matrix' attribute.");
    } else {
      pattern->matrix = MatrixFromString(matrixStr);
    }
  }
  return pattern;
}

static ColorStop* ParseColorStop(const DOMNode* node, PAGXDocument* doc) {
  auto stop = makeNodeFromXML<ColorStop>(node, doc);
  stop->offset = GetFloatAttribute(node, "offset", Default<ColorStop>().offset, doc);
  auto colorStr = GetAttribute(node, "color");
  if (!colorStr.empty()) {
    stop->color = GetColorAttribute(node, "color", doc);
  }
  return stop;
}

//==============================================================================
// Resource parsing
//==============================================================================

static Image* ParseImage(const DOMNode* node, PAGXDocument* doc) {
  auto image = makeNodeFromXML<Image>(node, doc);
  if (!image) {
    return nullptr;
  }
  const auto& source = GetAttribute(node, "source");
  auto data = DecodeBase64DataURI(source);
  if (data) {
    image->data = data;
  } else {
    image->filePath = source;
  }
  return image;
}

static PathData* ParsePathData(const DOMNode* node, PAGXDocument* doc) {
  auto pathData = makeNodeFromXML<PathData>(node, doc);
  if (!pathData) {
    return nullptr;
  }
  const auto& data = GetAttribute(node, "data");
  if (!data.empty()) {
    int sourceLine = pathData->sourceLine;
    int endLine = pathData->endLine;
    *pathData = PathDataFromSVGString(data);
    pathData->sourceLine = sourceLine;
    pathData->endLine = endLine;
  }
  return pathData;
}

static Composition* ParseComposition(const DOMNode* node, PAGXDocument* doc) {
  auto comp = makeNodeFromXML<Composition>(node, doc);
  if (!comp) {
    return nullptr;
  }
  comp->width = GetFloatAttribute(node, "width", Default<Composition>().width, doc);
  comp->height = GetFloatAttribute(node, "height", Default<Composition>().height, doc);
  auto viewModelAttr = GetAttribute(node, "viewModel");
  if (!viewModelAttr.empty() && viewModelAttr[0] == '@') {
    comp->viewModel = doc->findNode<ViewModel>(viewModelAttr.substr(1));
    if (!comp->viewModel)
      ReportError(doc, node,
                  "Resource '" + viewModelAttr + "' not found for 'viewModel' attribute.");
  }
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Layer") {
        auto layer = ParseLayer(child.get(), doc);
        if (layer) {
          comp->layers.push_back(layer);
        }
      } else if (child->name == "Animations") {
        ParseAnimations(child.get(), &comp->animations, doc);
      } else if (child->name == "DataBind") {
        auto bind = ParseDataBind(child.get(), doc);
        if (bind) comp->dataBinds.push_back(bind);
      } else {
        ReportError(
            doc, child.get(),
            "Element '" + child->name +
                "' is not allowed in 'Composition'. Expected: Layer, Animations, DataBind.");
      }
    }
    child = child->nextSibling;
  }
  return comp;
}

static KeyframeInterpolationType ParseKeyframeInterpolation(const std::string& value,
                                                            PAGXDocument* doc,
                                                            const DOMNode* node) {
  if (value.empty() || value == "linear") {
    return KeyframeInterpolationType::Linear;
  }
  if (value == "none") {
    return KeyframeInterpolationType::None;
  }
  if (value == "bezier") {
    return KeyframeInterpolationType::Bezier;
  }
  if (value == "hold") {
    return KeyframeInterpolationType::Hold;
  }
  if (value == "spring") {
    return KeyframeInterpolationType::Spring;
  }
  ReportError(doc, node, "Invalid interpolation value '" + value + "'.");
  return KeyframeInterpolationType::Linear;
}

static bool IsSpringAttributeName(const std::string& name) {
  return name == "springBounce" || name == "springStiffness" || name == "springDamping" ||
         name == "springMass" || name == "springModel";
}

static bool HasSpringAttributes(const DOMNode* node) {
  for (const auto& attribute : node->attributes) {
    if (IsSpringAttributeName(attribute.name)) {
      return true;
    }
  }
  return false;
}

static SpringEasing MakeRawSpringEasing(const DOMNode* node) {
  SpringEasing spring = {};
  spring.preserveRaw = true;
  for (const auto& attribute : node->attributes) {
    if (IsSpringAttributeName(attribute.name)) {
      spring.rawAttributes.emplace_back(attribute.name, attribute.value);
    }
  }
  return spring;
}

static bool ParseSpringDecimal(const std::string& text, long double* outValue) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' ||
                         text[begin] == '\r')) {
    ++begin;
  }
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' ||
                         text[end - 1] == '\r')) {
    --end;
  }
  if (begin == end) {
    return false;
  }
  bool negative = false;
  size_t pos = begin;
  if (text[pos] == '+' || text[pos] == '-') {
    negative = text[pos] == '-';
    ++pos;
  }
  long double mantissa = 0.0L;
  size_t fractionDigits = 0;
  bool seenDigit = false;
  bool seenDot = false;
  for (; pos < end; ++pos) {
    const char c = text[pos];
    if (c >= '0' && c <= '9') {
      seenDigit = true;
      mantissa = mantissa * 10.0L + static_cast<long double>(c - '0');
      if (!std::isfinite(mantissa)) {
        return false;
      }
      if (seenDot) {
        ++fractionDigits;
      }
    } else if (c == '.' && !seenDot) {
      seenDot = true;
    } else {
      return false;
    }
  }
  if (!seenDigit) {
    return false;
  }
  if (mantissa == 0.0L) {
    *outValue = 0.0L;
    return true;
  }
  long double divisor = 1.0L;
  for (size_t i = 0; i < fractionDigits; ++i) {
    divisor *= 10.0L;
    if (!std::isfinite(divisor)) {
      return false;
    }
  }
  const long double value = mantissa / divisor;
  if (!std::isfinite(value)) {
    return false;
  }
  *outValue = negative ? -value : value;
  return true;
}

enum class SpringFloatRange { Bounce, Stiffness, Damping, Mass };

static bool IsSpringValueInRange(long double value, SpringFloatRange range) {
  switch (range) {
    case SpringFloatRange::Bounce:
      return value >= static_cast<long double>(MinSpringBounce) &&
             value <= static_cast<long double>(MaxSpringBounce);
    case SpringFloatRange::Stiffness:
    case SpringFloatRange::Mass:
      return value > 0.0L;
    case SpringFloatRange::Damping:
      return value >= 0.0L;
  }
  return false;
}

static const char* SpringRangeErrorMessage(SpringFloatRange range) {
  switch (range) {
    case SpringFloatRange::Bounce:
      return "springBounce must be within [-0.5, 1].";
    case SpringFloatRange::Stiffness:
      return "springStiffness must be greater than 0.";
    case SpringFloatRange::Damping:
      return "springDamping must be greater than or equal to 0.";
    case SpringFloatRange::Mass:
      return "springMass must be greater than 0.";
  }
  return "";
}

static bool ParseSpringFloatAttribute(const DOMNode* node, const char* name, SpringFloatRange range,
                                      PAGXDocument* doc, float* result) {
  auto* text = node->findAttribute(name);
  if (text == nullptr || text->empty()) {
    ReportError(doc, node,
                std::string("Spring interpolation requires a '") + name +
                    "' attribute for this springModel.");
    return false;
  }
  long double value = 0.0L;
  if (!ParseSpringDecimal(*text, &value)) {
    ReportError(doc, node,
                std::string("Invalid value '") + *text + "' for '" + name + "' attribute.");
    return false;
  }
  if (!IsSpringValueInRange(value, range)) {
    ReportError(doc, node, SpringRangeErrorMessage(range));
    return false;
  }
  if (value < -static_cast<long double>(FLT_MAX) || value > static_cast<long double>(FLT_MAX)) {
    ReportError(doc, node,
                std::string("Invalid value '") + *text + "' for '" + name + "' attribute.");
    return false;
  }
  const float narrowed = static_cast<float>(value);
  if (!std::isfinite(narrowed) ||
      !IsSpringValueInRange(static_cast<long double>(narrowed), range)) {
    ReportError(doc, node, SpringRangeErrorMessage(range));
    return false;
  }
  *result = narrowed;
  return true;
}

// Reads the spring parameters of one keyframe or transition. Invalid declarations report an
// error and keep the authored attributes verbatim so exporting does not invent a default curve.
static SpringEasing ParseSpringEasing(const DOMNode* node, PAGXDocument* doc) {
  auto* modelText = node->findAttribute("springModel");
  if (modelText != nullptr && *modelText != "normalized-v1" && *modelText != "physical-v1") {
    if (modelText->empty()) {
      ReportError(doc, node, "springModel must not be empty.");
    } else {
      ReportError(doc, node, "Unsupported springModel '" + *modelText + "'.");
    }
    return MakeRawSpringEasing(node);
  }
  SpringEasing spring = {};
  const bool physical = modelText != nullptr && *modelText == "physical-v1";
  spring.model = physical ? SpringEasingModel::PhysicalV1 : SpringEasingModel::NormalizedV1;
  if (!physical) {
    if (node->findAttribute("springStiffness") != nullptr ||
        node->findAttribute("springDamping") != nullptr ||
        node->findAttribute("springMass") != nullptr) {
      ReportError(doc, node,
                  "springStiffness, springDamping and springMass require "
                  "springModel=\"physical-v1\".");
      return MakeRawSpringEasing(node);
    }
    if (!ParseSpringFloatAttribute(node, "springBounce", SpringFloatRange::Bounce, doc,
                                   &spring.bounce)) {
      return MakeRawSpringEasing(node);
    }
    return spring;
  }
  if (node->findAttribute("springBounce") != nullptr) {
    ReportError(doc, node, "springBounce requires springModel=\"normalized-v1\".");
    return MakeRawSpringEasing(node);
  }
  if (!ParseSpringFloatAttribute(node, "springStiffness", SpringFloatRange::Stiffness, doc,
                                 &spring.stiffness) ||
      !ParseSpringFloatAttribute(node, "springDamping", SpringFloatRange::Damping, doc,
                                 &spring.damping) ||
      !ParseSpringFloatAttribute(node, "springMass", SpringFloatRange::Mass, doc, &spring.mass)) {
    return MakeRawSpringEasing(node);
  }
  return spring;
}

static SpringEasing ParseNodeSpringAttributes(const DOMNode* node,
                                              KeyframeInterpolationType interpolation,
                                              PAGXDocument* doc) {
  if (interpolation == KeyframeInterpolationType::Spring) {
    return ParseSpringEasing(node, doc);
  }
  if (HasSpringAttributes(node)) {
    ReportError(doc, node, "Spring attributes require interpolation=\"spring\".");
    return MakeRawSpringEasing(node);
  }
  return {};
}

static bool LooksLikeInteger(const std::string& value) {
  if (value.empty()) {
    return false;
  }
  size_t i = value[0] == '-' ? 1 : 0;
  if (i == value.size()) {
    return false;
  }
  for (; i < value.size(); ++i) {
    if (value[i] < '0' || value[i] > '9') {
      return false;
    }
  }
  return true;
}

static bool LooksLikeFloat(const std::string& value) {
  if (value.empty()) {
    return false;
  }
  char* end = nullptr;
  float f = strtof(value.c_str(), &end);
  if (end != value.c_str() && *end == '\0') {
    return std::isfinite(f);
  }
  return false;
}

static bool ParseFiniteFloatList(const std::string& text, std::vector<float>* values) {
  values->clear();
  const char* current = text.c_str();
  const char* end = current + text.size();
  while (current < end) {
    while (current < end && std::isspace(static_cast<unsigned char>(*current))) {
      ++current;
    }
    if (current == end) {
      return false;
    }
    char* valueEnd = nullptr;
    float value = std::strtof(current, &valueEnd);
    if (valueEnd == current || !std::isfinite(value)) {
      return false;
    }
    values->push_back(value);
    current = valueEnd;
    bool hadWhitespace = false;
    while (current < end && std::isspace(static_cast<unsigned char>(*current))) {
      hadWhitespace = true;
      ++current;
    }
    if (current == end) {
      return true;
    }
    if (*current == ',') {
      ++current;
      while (current < end && std::isspace(static_cast<unsigned char>(*current))) {
        ++current;
      }
      if (current == end || *current == ',') {
        return false;
      }
    } else if (!hadWhitespace) {
      return false;
    }
  }
  return false;
}

// Parses a keyframe value string into the typed representation T. Numeric, bool and color
// specializations are strict: any malformed or out-of-range input is reported via ReportError and
// falls back to a zero/default value, so a typo never silently produces a misleading animation.
// std::string and ImageRef are intentionally lenient pass-throughs because every string is a valid
// payload for them (ImageRef only strips an optional leading '@' reference marker). The unspecialized
// primary template is unreachable for supported attribute types and merely returns a default-constructed T.
template <typename T>
static T ParseTypedValue(const std::string&, PAGXDocument*, const DOMNode*) {
  return T{};
}

template <>
float ParseTypedValue<float>(const std::string& value, PAGXDocument* doc, const DOMNode* node) {
  float result = 0;
  if (!ParseStrictFloat(value, &result)) {
    ReportError(doc, node, "Invalid float keyframe value '" + value + "'.");
    return 0.0f;
  }
  return result;
}

template <>
bool ParseTypedValue<bool>(const std::string& value, PAGXDocument* doc, const DOMNode* node) {
  bool result = false;
  if (!ParseStrictBool(value, &result)) {
    ReportError(doc, node, "Invalid bool keyframe value '" + value + "'.");
    return false;
  }
  return result;
}

template <>
int ParseTypedValue<int>(const std::string& value, PAGXDocument* doc, const DOMNode* node) {
  int result = 0;
  bool outOfRange = false;
  if (!ParseStrictInt(value, &result, &outOfRange)) {
    if (outOfRange) {
      ReportError(doc, node, "Int keyframe value '" + value + "' out of range.");
    } else {
      ReportError(doc, node, "Invalid int keyframe value '" + value + "'.");
    }
    return 0;
  }
  return result;
}

template <>
std::string ParseTypedValue<std::string>(const std::string& value, PAGXDocument*, const DOMNode*) {
  return value;
}

template <>
ImageRef ParseTypedValue<ImageRef>(const std::string& value, PAGXDocument*, const DOMNode*) {
  ImageRef ref = {};
  ref.id = !value.empty() && value[0] == '@' ? value.substr(1) : value;
  return ref;
}

template <>
Color ParseTypedValue<Color>(const std::string& value, PAGXDocument* doc, const DOMNode* node) {
  bool valid = false;
  auto color = ParseColor(value, &valid);
  if (!valid) {
    ReportError(doc, node, "Invalid color keyframe value '" + value + "'.");
  }
  return color;
}

template <>
Matrix ParseTypedValue<Matrix>(const std::string& value, PAGXDocument*, const DOMNode*) {
  // MatrixFromString accepts the same "a,b,c,d,tx,ty" form used for the matrix attribute; an
  // unparseable value yields the identity matrix.
  return MatrixFromString(value);
}

template <>
Matrix3D ParseTypedValue<Matrix3D>(const std::string& value, PAGXDocument* doc,
                                   const DOMNode* node) {
  std::vector<float> values = {};
  if (!ParseFiniteFloatList(value, &values) || values.size() != 16) {
    ReportError(doc, node, "Invalid matrix3D keyframe value (expected 16 finite numbers).");
    return {};
  }
  Matrix3D result = {};
  for (size_t i = 0; i < 16; ++i) {
    result.values[i] = values[i];
  }
  if (!IsInvertibleMatrix3D(result)) {
    ReportError(doc, node, "matrix3D keyframe value must be invertible.");
    return {};
  }
  return result;
}

template <typename T>
static void ParseKeyframes(const DOMNode* channelNode, TypedChannel<T>* channel,
                           PAGXDocument* doc) {
  auto child = channelNode->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Key") {
        Keyframe<T> key = {};
        key.time = GetInt64Attribute(child.get(), "time", 0, doc);
        key.value = ParseTypedValue<T>(GetAttribute(child.get(), "value"), doc, child.get());
        key.interpolation = ParseKeyframeInterpolation(GetAttribute(child.get(), "interpolation"),
                                                       doc, child.get());
        key.spring = ParseNodeSpringAttributes(child.get(), key.interpolation, doc);
        auto bezierOut = GetAttribute(child.get(), "bezierOut");
        if (bezierOut.empty()) {
          bezierOut = GetAttribute(child.get(), "bezier-out");
        }
        if (!bezierOut.empty()) {
          bool valid = false;
          key.bezierOut = ParsePoint(bezierOut, &valid);
          if (!valid) {
            ReportError(doc, child.get(), "Invalid bezierOut value '" + bezierOut + "'.");
          }
        }
        auto bezierIn = GetAttribute(child.get(), "bezierIn");
        if (bezierIn.empty()) {
          bezierIn = GetAttribute(child.get(), "bezier-in");
        }
        if (!bezierIn.empty()) {
          bool valid = false;
          key.bezierIn = ParsePoint(bezierIn, &valid);
          if (!valid) {
            ReportError(doc, child.get(), "Invalid bezierIn value '" + bezierIn + "'.");
          }
        }
        channel->keyframes.push_back(key);
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name + "' is not allowed in 'Channel'. Expected: Key.");
      }
    }
    child = child->nextSibling;
  }
}

static Channel* ParseChannel(const DOMNode* node, PAGXDocument* doc) {
  auto type = GetAttribute(node, "type");
  auto firstValue = EmptyString();
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element && child->name == "Key") {
      firstValue = GetAttribute(child.get(), "value");
      break;
    }
    child = child->nextSibling;
  }
  if (type.empty()) {
    // Infer the channel type from the first keyframe value when no explicit type is given. Probes
    // run most-specific to least-specific so a value that is valid for several types resolves to
    // the narrowest interpretation: color (#RGB / named) is checked before bool/int because some
    // color tokens could otherwise be misread; bool ("true"/"false") before image; image ("@id")
    // before the numeric probes; a list of exactly 16 finite numbers as matrix3D before the scalar
    // probes; integer before float (every integer also parses as a float); and string is the final
    // catch-all that always succeeds.
    bool colorValid = false;
    if (!firstValue.empty()) {
      ParseColor(firstValue, &colorValid);
    }
    if (colorValid) {
      type = "color";
    } else if (firstValue == "true" || firstValue == "false") {
      type = "bool";
    } else if (!firstValue.empty() && firstValue[0] == '@') {
      type = "image";
    } else {
      std::vector<float> matrix3DValues = {};
      if (ParseFiniteFloatList(firstValue, &matrix3DValues) && matrix3DValues.size() == 16) {
        type = "matrix3D";
      } else if (LooksLikeInteger(firstValue)) {
        type = "int";
      } else if (LooksLikeFloat(firstValue)) {
        type = "float";
      } else {
        type = "string";
      }
    }
  }

  Channel* result = nullptr;
  if (type == "float" || type == "number") {
    auto ch = makeNodeFromXML<TypedChannel<float>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "bool") {
    auto ch = makeNodeFromXML<TypedChannel<bool>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "int" || type == "enum") {
    auto ch = makeNodeFromXML<TypedChannel<int>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "string" || type == "text") {
    auto ch = makeNodeFromXML<TypedChannel<std::string>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "image" || type == "imageRef") {
    auto ch = makeNodeFromXML<TypedChannel<ImageRef>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "color") {
    auto ch = makeNodeFromXML<TypedChannel<Color>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "matrix") {
    auto ch = makeNodeFromXML<TypedChannel<Matrix>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else if (type == "matrix3D") {
    auto ch = makeNodeFromXML<TypedChannel<Matrix3D>>(node, doc);
    ParseKeyframes(node, ch, doc);
    result = ch;
  } else {
    ReportError(doc, node, "Invalid Channel type '" + type + "'.");
  }

  if (result != nullptr) {
    result->pivotInterpolation = GetBoolAttribute(node, "pivotInterpolation", false, doc);
    result->name = GetAttribute(node, "name");
    if (result->name.empty()) {
      ReportError(doc, node, "Channel requires a non-empty 'name' attribute.");
    }
  }
  return result;
}

static AnimationObject* ParseAnimationObject(const DOMNode* node, PAGXDocument* doc) {
  auto object = makeNodeFromXML<AnimationObject>(node, doc);
  if (!object) {
    return nullptr;
  }
  object->target = GetAttribute(node, "target");
  if (object->target.empty()) {
    ReportError(doc, node, "Object requires a non-empty 'target' attribute.");
  } else {
    // ColorMatrixFilter exposes only a full 20-element matrix with no animatable scalar channel,
    // so the runtime cannot apply per-channel keyframes to it. Reject the animation explicitly
    // instead of silently ignoring it at runtime.
    auto* targetNode = doc->findNode(object->target);
    if (targetNode != nullptr && targetNode->nodeType() == NodeType::ColorMatrixFilter) {
      ReportError(doc, node,
                  "Animating a ColorMatrixFilter is not supported; it has no animatable channel.");
    }
  }
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Channel") {
        auto ch = ParseChannel(child.get(), doc);
        if (ch != nullptr) {
          object->channels.push_back(ch);
        }
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name + "' is not allowed in 'Object'. Expected: Channel.");
      }
    }
    child = child->nextSibling;
  }
  return object;
}

static Animation* ParseAnimation(const DOMNode* node, PAGXDocument* doc) {
  auto animation = makeNodeFromXML<Animation>(node, doc);
  if (!animation) {
    return nullptr;
  }
  animation->duration = GetInt64Attribute(node, "duration", 0, doc);
  animation->frameRate = GetFloatAttribute(node, "frameRate", 60.0f, doc);
  auto loop = GetAttribute(node, "loop", "once");
  if (loop == "once") {
    animation->loop = LoopMode::Once;
  } else if (loop == "loop") {
    animation->loop = LoopMode::Loop;
  } else if (loop == "pingPong") {
    animation->loop = LoopMode::PingPong;
  } else {
    ReportError(doc, node, "Invalid Animation loop value '" + loop + "'.");
  }
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Object") {
        auto object = ParseAnimationObject(child.get(), doc);
        if (object != nullptr) {
          animation->objects.push_back(object);
        }
      } else {
        ReportError(
            doc, child.get(),
            "Element '" + child->name + "' is not allowed in 'Animation'. Expected: Object.");
      }
    }
    child = child->nextSibling;
  }
  return animation;
}

// =============================================================================
// State Machine Parsing
// =============================================================================

static TransitionCondition* ParseCondition(const DOMNode* node, PAGXDocument* doc) {
  auto condition = makeNodeFromXML<TransitionCondition>(node, doc);
  if (!condition) {
    return nullptr;
  }
  condition->inputName = GetAttribute(node, "input");
  if (condition->inputName.empty()) {
    ReportError(doc, node, "Condition requires a non-empty 'input' attribute.");
    return condition;
  }
  auto opStr = GetAttribute(node, "op");
  if (opStr == "equal") {
    condition->op = TransitionConditionOp::Equal;
  } else if (opStr == "notEqual") {
    condition->op = TransitionConditionOp::NotEqual;
  } else if (opStr == "lessThan") {
    condition->op = TransitionConditionOp::LessThan;
  } else if (opStr == "lessThanOrEqual") {
    condition->op = TransitionConditionOp::LessThanOrEqual;
  } else if (opStr == "greaterThan") {
    condition->op = TransitionConditionOp::GreaterThan;
  } else if (opStr == "greaterThanOrEqual") {
    condition->op = TransitionConditionOp::GreaterThanOrEqual;
  } else if (opStr == "trigger") {
    condition->op = TransitionConditionOp::Trigger;
  } else {
    ReportError(doc, node, "Condition requires a valid 'op' attribute.");
    return condition;
  }
  if (condition->op != TransitionConditionOp::Trigger) {
    auto valueStr = GetAttribute(node, "value");
    if (valueStr.empty()) {
      ReportError(doc, node,
                  "Condition requires a non-empty 'value' attribute for op '" + opStr + "'.");
      return condition;
    }
    condition->valueBool = (valueStr == "true");
    if (!condition->valueBool && valueStr != "false") {
      condition->valueNumber = GetFloatAttribute(node, "value", 0.0f, doc);
    }
  }
  return condition;
}

static StateTransition* ParseTransition(const DOMNode* node, PAGXDocument* doc) {
  auto transition = makeNodeFromXML<StateTransition>(node, doc);
  if (!transition) {
    return nullptr;
  }
  transition->from = GetAttribute(node, "from");
  transition->to = GetAttribute(node, "to");
  if (transition->from.empty() || transition->to.empty()) {
    ReportError(doc, node, "Transition requires non-empty 'from' and 'to' attributes.");
    return transition;
  }
  transition->duration = GetInt64Attribute(node, "duration", 0, doc);
  transition->frameRate = GetFloatAttribute(node, "frameRate", 60.0f, doc);
  auto interp = GetAttribute(node, "interpolation", "linear");
  transition->interpolation = ParseKeyframeInterpolation(interp, doc, node);
  if (transition->interpolation == KeyframeInterpolationType::Bezier) {
    const char* bezierOutName = node->findAttribute("bezierOut") ? "bezierOut" : "bezier-out";
    const char* bezierInName = node->findAttribute("bezierIn") ? "bezierIn" : "bezier-in";
    transition->bezierOut = GetPointAttribute(node, bezierOutName, {0.0f, 0.0f}, doc);
    transition->bezierIn = GetPointAttribute(node, bezierInName, {0.0f, 0.0f}, doc);
  }
  transition->spring = ParseNodeSpringAttributes(node, transition->interpolation, doc);
  transition->enableEarlyExit = GetBoolAttribute(node, "earlyExit", false, doc);
  transition->pauseOnExit = GetBoolAttribute(node, "pauseOnExit", false, doc);
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element && child->name == "Condition") {
      auto condition = ParseCondition(child.get(), doc);
      if (condition != nullptr) {
        transition->conditions.push_back(condition);
      }
    } else if (child->type == DOMNodeType::Element) {
      ReportError(
          doc, child.get(),
          "Element '" + child->name + "' is not allowed in 'Transition'. Expected: Condition.");
    }
    child = child->nextSibling;
  }
  return transition;
}

static State* ParseState(const DOMNode* node, PAGXDocument* doc) {
  auto state = makeNodeFromXML<AnimationState>(node, doc);
  if (!state) {
    return nullptr;
  }
  state->name = GetAttribute(node, "name");
  if (state->name.empty()) {
    ReportError(doc, node, "State requires a non-empty 'name' attribute.");
    return state;
  }
  auto animationAttr = GetAttribute(node, "animation");
  if (!animationAttr.empty() && animationAttr[0] == '@') {
    state->animationId = animationAttr.substr(1);
  } else if (!animationAttr.empty()) {
    ReportError(doc, node,
                "State 'animation' must reference an Animation by id (e.g. \"@id\"), got '" +
                    animationAttr + "'.");
  }
  return state;
}

static StateRegion* ParseStateRegion(const DOMNode* node, PAGXDocument* doc) {
  auto region = makeNodeFromXML<StateRegion>(node, doc);
  if (!region) {
    return nullptr;
  }
  region->name = GetAttribute(node, "name");
  region->initialState = GetAttribute(node, "initialState");
  if (region->initialState.empty()) {
    ReportError(doc, node, "StateRegion requires a non-empty 'initialState' attribute.");
  }
  auto child = node->firstChild;
  while (child) {
    if (child->type != DOMNodeType::Element) {
      child = child->nextSibling;
      continue;
    }
    if (child->name == "States") {
      auto stateChild = child->firstChild;
      while (stateChild) {
        if (stateChild->type == DOMNodeType::Element && stateChild->name == "State") {
          auto st = ParseState(stateChild.get(), doc);
          if (st != nullptr) {
            region->states.push_back(st);
          }
        } else if (stateChild->type == DOMNodeType::Element) {
          ReportError(
              doc, stateChild.get(),
              "Element '" + stateChild->name + "' is not allowed in 'States'. Expected: State.");
        }
        stateChild = stateChild->nextSibling;
      }
    } else if (child->name == "Transitions") {
      auto transChild = child->firstChild;
      while (transChild) {
        if (transChild->type == DOMNodeType::Element && transChild->name == "Transition") {
          auto tr = ParseTransition(transChild.get(), doc);
          if (tr != nullptr) {
            region->transitions.push_back(tr);
          }
        } else if (transChild->type == DOMNodeType::Element) {
          ReportError(doc, transChild.get(),
                      "Element '" + transChild->name +
                          "' is not allowed in 'Transitions'. Expected: Transition.");
        }
        transChild = transChild->nextSibling;
      }
    } else {
      ReportError(doc, child.get(),
                  "Element '" + child->name +
                      "' is not allowed in 'StateRegion'. Expected: States, "
                      "Transitions.");
    }
    child = child->nextSibling;
  }
  return region;
}

static StateMachine* ParseStateMachine(const DOMNode* node, PAGXDocument* doc) {
  auto sm = makeNodeFromXML<StateMachine>(node, doc);
  if (!sm) {
    return nullptr;
  }
  auto child = node->firstChild;
  while (child) {
    if (child->type != DOMNodeType::Element) {
      child = child->nextSibling;
      continue;
    }
    if (child->name == "Inputs") {
      auto inputChild = child->firstChild;
      while (inputChild) {
        if (inputChild->type == DOMNodeType::Element && inputChild->name == "Input") {
          auto input = makeNodeFromXML<StateMachineInput>(inputChild.get(), doc);
          if (input) {
            input->name = GetAttribute(inputChild.get(), "name");
            auto typeStr = GetAttribute(inputChild.get(), "type");
            if (typeStr == "bool") {
              input->type = StateMachineInputType::Bool;
              input->defaultBool = GetBoolAttribute(inputChild.get(), "default", false, doc);
            } else if (typeStr == "number") {
              input->type = StateMachineInputType::Number;
              input->defaultNumber = GetFloatAttribute(inputChild.get(), "default", 0.0f, doc);
            } else if (typeStr == "trigger") {
              input->type = StateMachineInputType::Trigger;
            } else {
              ReportError(doc, inputChild.get(),
                          "Input requires a valid 'type' attribute ('bool', 'number', or "
                          "'trigger').");
            }
            if (input->name.empty()) {
              ReportError(doc, inputChild.get(), "Input requires a non-empty 'name' attribute.");
            }
            sm->inputs.push_back(input);
          }
        } else if (inputChild->type == DOMNodeType::Element) {
          ReportError(
              doc, inputChild.get(),
              "Element '" + inputChild->name + "' is not allowed in 'Inputs'. Expected: Input.");
        }
        inputChild = inputChild->nextSibling;
      }
    } else if (child->name == "StateRegion") {
      auto region = ParseStateRegion(child.get(), doc);
      if (region != nullptr) {
        sm->regions.push_back(region);
      }
    } else {
      ReportError(doc, child.get(),
                  "Element '" + child->name +
                      "' is not allowed in 'StateMachine'. Expected: Inputs, StateRegion.");
    }
    child = child->nextSibling;
  }
  if (sm->regions.empty()) {
    ReportError(doc, node, "StateMachine requires at least one StateRegion.");
  }
  return sm;
}

static void ParseAnimations(const DOMNode* node, std::vector<Node*>* animations,
                            PAGXDocument* doc) {
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Animation") {
        auto animation = ParseAnimation(child.get(), doc);
        if (animation != nullptr) {
          animations->push_back(animation);
        }
      } else if (child->name == "StateMachine") {
        auto* sm = ParseStateMachine(child.get(), doc);
        if (sm != nullptr) {
          animations->push_back(sm);
        }
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name +
                        "' is not allowed in 'Animations'. Expected: Animation or StateMachine.");
      }
    }
    child = child->nextSibling;
  }
}

static Font* ParseFont(const DOMNode* node, PAGXDocument* doc) {
  auto font = makeNodeFromXML<Font>(node, doc);
  if (!font) {
    return nullptr;
  }
  font->unitsPerEm = GetIntAttribute(node, "unitsPerEm", Default<Font>().unitsPerEm, doc);
  font->file = GetAttribute(node, "file");
  font->fileOriginal = font->file;
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Glyph") {
        auto glyph = ParseGlyph(child.get(), doc);
        if (glyph) {
          font->glyphs.push_back(glyph);
        }
      } else {
        ReportError(doc, child.get(),
                    "Element '" + child->name + "' is not allowed in 'Font'. Expected: Glyph.");
      }
    }
    child = child->nextSibling;
  }
  return font;
}

static Glyph* ParseGlyph(const DOMNode* node, PAGXDocument* doc) {
  auto glyph = makeNodeFromXML<Glyph>(node, doc);
  if (!glyph) {
    return nullptr;
  }
  auto pathAttr = GetAttribute(node, "path");
  if (!pathAttr.empty()) {
    if (pathAttr[0] == '@') {
      glyph->path = doc->findNode<PathData>(pathAttr.substr(1));
      if (!glyph->path) {
        ReportError(doc, node,
                    "Resource '@" + pathAttr.substr(1) + "' not found for 'path' attribute.");
      }
    } else {
      glyph->path = doc->makeNode<PathData>();
      *glyph->path = PathDataFromSVGString(pathAttr);
      glyph->path->sourceLine = node->line;
      glyph->path->endLine = node->endLine;
    }
  }
  const auto& imageAttr = GetAttribute(node, "image");
  if (!imageAttr.empty()) {
    if (imageAttr[0] == '@') {
      // Reference to existing Image resource
      glyph->image = doc->findNode<Image>(imageAttr.substr(1));
      if (!glyph->image) {
        ReportError(doc, node,
                    "Resource '@" + imageAttr.substr(1) + "' not found for 'image' attribute.");
      }
    } else {
      // Inline image source (data URI or file path)
      glyph->image = doc->makeNode<Image>();
      auto data = DecodeBase64DataURI(imageAttr);
      if (data) {
        glyph->image->data = data;
      } else {
        glyph->image->filePath = imageAttr;
      }
    }
  }
  auto offsetStr = GetAttribute(node, "offset");
  if (!offsetStr.empty()) {
    glyph->offset = GetPointAttribute(node, "offset", Default<Glyph>().offset, doc);
  }
  glyph->advance = GetFloatAttribute(node, "advance", Default<Glyph>().advance, doc);
  return glyph;
}

static std::vector<Point> ParseSemicolonSeparatedPoints(const std::string& str) {
  std::vector<Point> result = {};
  const char* ptr = str.c_str();
  const char* end = ptr + str.size();
  while (ptr < end) {
    while (ptr < end && (*ptr == ' ' || *ptr == '\t' || *ptr == ';')) {
      ++ptr;
    }
    if (ptr >= end) {
      break;
    }
    char* endPtr = nullptr;
    float x = strtof(ptr, &endPtr);
    if (endPtr == ptr) {
      break;
    }
    ptr = endPtr;
    while (ptr < end && (*ptr == ' ' || *ptr == '\t' || *ptr == ',')) {
      ++ptr;
    }
    float y = strtof(ptr, &endPtr);
    if (endPtr == ptr) {
      break;
    }
    ptr = endPtr;
    result.push_back({x, y});
  }
  return result;
}

static GlyphRun* ParseGlyphRun(const DOMNode* node, PAGXDocument* doc) {
  auto run = makeNodeFromXML<GlyphRun>(node, doc);
  if (!run) {
    return nullptr;
  }
  auto fontAttr = GetAttribute(node, "font");
  if (!fontAttr.empty() && fontAttr[0] == '@') {
    auto fontId = fontAttr.substr(1);
    run->font = doc->findNode<Font>(fontId);
    if (!run->font) {
      ReportError(doc, node, "Resource '" + fontAttr + "' not found for 'font' attribute.");
    }
  }
  run->fontSize = GetFloatAttribute(node, "fontSize", Default<GlyphRun>().fontSize, doc);
  run->x = GetFloatAttribute(node, "x", Default<GlyphRun>().x, doc);
  run->y = GetFloatAttribute(node, "y", Default<GlyphRun>().y, doc);

  // Parse glyphs regardless of whether font is valid, to maintain data consistency.
  auto glyphsStr = GetAttribute(node, "glyphs");
  if (!glyphsStr.empty()) {
    const char* ptr = glyphsStr.c_str();
    const char* end = ptr + glyphsStr.size();
    while (ptr < end) {
      while (ptr < end && (*ptr == ' ' || *ptr == '\t' || *ptr == ',')) {
        ++ptr;
      }
      if (ptr >= end) {
        break;
      }
      char* endPtr = nullptr;
      long value = strtol(ptr, &endPtr, 10);
      if (endPtr == ptr) {
        ReportError(doc, node,
                    "Invalid 'glyphs' value: parse error at position " +
                        std::to_string(ptr - glyphsStr.c_str()) + ".");
        break;
      }
      if (value < 0 || value > 65535) {
        ReportError(doc, node,
                    "Invalid 'glyphs' value: glyph index " + std::to_string(value) +
                        " out of range [0, 65535].");
        break;
      }
      run->glyphs.push_back(static_cast<uint16_t>(value));
      ptr = endPtr;
    }
  }

  // Parse xOffsets (comma-separated x offsets)
  auto xOffsetsStr = GetAttribute(node, "xOffsets");
  if (!xOffsetsStr.empty()) {
    run->xOffsets = ParseFloatList(xOffsetsStr);
  }

  // Parse positions
  auto posStr = GetAttribute(node, "positions");
  if (!posStr.empty()) {
    run->positions = ParseSemicolonSeparatedPoints(posStr);
  }

  // Parse anchors
  auto anchorsStr = GetAttribute(node, "anchors");
  if (!anchorsStr.empty()) {
    run->anchors = ParseSemicolonSeparatedPoints(anchorsStr);
  }

  // Parse scales
  auto scalesStr = GetAttribute(node, "scales");
  if (!scalesStr.empty()) {
    run->scales = ParseSemicolonSeparatedPoints(scalesStr);
  }

  // Parse rotations (comma-separated angles in degrees)
  auto rotationsStr = GetAttribute(node, "rotations");
  if (!rotationsStr.empty()) {
    run->rotations = ParseFloatList(rotationsStr);
  }

  // Parse skews (comma-separated angles in degrees)
  auto skewsStr = GetAttribute(node, "skews");
  if (!skewsStr.empty()) {
    run->skews = ParseFloatList(skewsStr);
  }

  // Parse linebox bounds (x,y,w,h)
  auto boundsStr = GetAttribute(node, "bounds");
  if (!boundsStr.empty()) {
    auto values = ParseFloatList(boundsStr);
    if (values.size() >= 4) {
      run->bounds = Rect::MakeXYWH(values[0], values[1], values[2], values[3]);
    } else {
      ReportError(doc, node, "Invalid 'bounds' value (expected 4 numbers).");
    }
  }

  return run;
}

//==============================================================================
// Layer style parsing
//==============================================================================

template <typename T>
static void ParseShadowAttributes(const DOMNode* node, PAGXDocument* doc, float& offsetX,
                                  float& offsetY, float& blurX, float& blurY, Color& color) {
  offsetX = GetFloatAttribute(node, "offsetX", Default<T>().offsetX, doc);
  offsetY = GetFloatAttribute(node, "offsetY", Default<T>().offsetY, doc);
  blurX = GetFloatAttribute(node, "blurX", Default<T>().blurX, doc);
  blurY = GetFloatAttribute(node, "blurY", Default<T>().blurY, doc);
  auto colorStr = GetAttribute(node, "color");
  if (!colorStr.empty()) {
    color = GetColorAttribute(node, "color", doc);
  }
}

static NoiseStyle* ParseNoiseStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<NoiseStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects =
      GetBoolAttribute(node, "excludeChildEffects", Default<NoiseStyle>().excludeChildEffects, doc);
  style->mode = GET_ENUM(node, "mode", "mono", doc, NoiseMode);
  style->size = GetFloatAttribute(node, "size", Default<NoiseStyle>().size, doc);
  style->density = GetFloatAttribute(node, "density", Default<NoiseStyle>().density, doc);
  style->seed = GetFloatAttribute(node, "seed", Default<NoiseStyle>().seed, doc);
  auto colorStr = GetAttribute(node, "color");
  if (!colorStr.empty()) {
    style->color = GetColorAttribute(node, "color", doc);
  }
  auto firstColorStr = GetAttribute(node, "firstColor");
  if (!firstColorStr.empty()) {
    style->firstColor = GetColorAttribute(node, "firstColor", doc);
  }
  auto secondColorStr = GetAttribute(node, "secondColor");
  if (!secondColorStr.empty()) {
    style->secondColor = GetColorAttribute(node, "secondColor", doc);
  }
  style->opacity = GetFloatAttribute(node, "opacity", Default<NoiseStyle>().opacity, doc);
  return style;
}

static DropShadowStyle* ParseDropShadowStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<DropShadowStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects = GetBoolAttribute(
      node, "excludeChildEffects", Default<DropShadowStyle>().excludeChildEffects, doc);
  ParseShadowAttributes<DropShadowStyle>(node, doc, style->offsetX, style->offsetY, style->blurX,
                                         style->blurY, style->color);
  style->spread = GetFloatAttribute(node, "spread", Default<DropShadowStyle>().spread, doc);
  style->showBehindLayer =
      GetBoolAttribute(node, "showBehindLayer", Default<DropShadowStyle>().showBehindLayer, doc);
  return style;
}

static InnerShadowStyle* ParseInnerShadowStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<InnerShadowStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects = GetBoolAttribute(
      node, "excludeChildEffects", Default<InnerShadowStyle>().excludeChildEffects, doc);
  ParseShadowAttributes<InnerShadowStyle>(node, doc, style->offsetX, style->offsetY, style->blurX,
                                          style->blurY, style->color);
  style->spread = GetFloatAttribute(node, "spread", Default<InnerShadowStyle>().spread, doc);
  return style;
}

static BackgroundBlurStyle* ParseBackgroundBlurStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<BackgroundBlurStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects = GetBoolAttribute(
      node, "excludeChildEffects", Default<BackgroundBlurStyle>().excludeChildEffects, doc);
  style->blurX = GetFloatAttribute(node, "blurX", Default<BackgroundBlurStyle>().blurX, doc);
  style->blurY = GetFloatAttribute(node, "blurY", Default<BackgroundBlurStyle>().blurY, doc);
  style->tileMode = GET_ENUM(node, "tileMode", "mirror", doc, TileMode);
  return style;
}

static GlassStyle* ParseGlassStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<GlassStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects =
      GetBoolAttribute(node, "excludeChildEffects", Default<GlassStyle>().excludeChildEffects, doc);
  style->refraction = GetFloatAttribute(node, "refraction", Default<GlassStyle>().refraction, doc);
  style->depth = GetFloatAttribute(node, "depth", Default<GlassStyle>().depth, doc);
  style->frost = GetFloatAttribute(node, "frost", Default<GlassStyle>().frost, doc);
  style->dispersion = GetFloatAttribute(node, "dispersion", Default<GlassStyle>().dispersion, doc);
  style->splay = GetFloatAttribute(node, "splay", Default<GlassStyle>().splay, doc);
  style->lightAngle = GetFloatAttribute(node, "lightAngle", Default<GlassStyle>().lightAngle, doc);
  style->lightIntensity =
      GetFloatAttribute(node, "lightIntensity", Default<GlassStyle>().lightIntensity, doc);
  return style;
}

//==============================================================================
// Layer filter parsing
//==============================================================================

static NoiseFilter* ParseNoiseFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<NoiseFilter>(node, doc, NodeType::NoiseFilter);
  if (!filter) {
    return nullptr;
  }
  filter->mode = GET_ENUM(node, "mode", "mono", doc, NoiseMode);
  filter->size = GetFloatAttribute(node, "size", Default<NoiseFilter>().size, doc);
  filter->density = GetFloatAttribute(node, "density", Default<NoiseFilter>().density, doc);
  filter->seed = GetFloatAttribute(node, "seed", Default<NoiseFilter>().seed, doc);
  filter->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  auto colorStr = GetAttribute(node, "color");
  if (!colorStr.empty()) {
    filter->color = GetColorAttribute(node, "color", doc);
  }
  auto firstColorStr = GetAttribute(node, "firstColor");
  if (!firstColorStr.empty()) {
    filter->firstColor = GetColorAttribute(node, "firstColor", doc);
  }
  auto secondColorStr = GetAttribute(node, "secondColor");
  if (!secondColorStr.empty()) {
    filter->secondColor = GetColorAttribute(node, "secondColor", doc);
  }
  filter->opacity = GetFloatAttribute(node, "opacity", Default<NoiseFilter>().opacity, doc);
  return filter;
}

static float GetTextureFloatAttribute(const DOMNode* node, const std::string& name,
                                      float defaultValue, PAGXDocument* doc) {
  auto* value = node->findAttribute(name);
  if (value == nullptr || value->empty()) {
    return defaultValue;
  }
  float parsed = 0;
  if (!ParseFiniteFloat(*value, &parsed)) {
    ReportWarning(doc, node, "Invalid finite value '" + *value + "' for '" + name + "' attribute.");
    return defaultValue;
  }
  return parsed;
}

static TextureFilter* ParseTextureFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<TextureFilter>(node, doc, NodeType::TextureFilter);
  if (!filter) {
    return nullptr;
  }
  filter->sizeX = GetTextureFloatAttribute(node, "sizeX", Default<TextureFilter>().sizeX, doc);
  filter->sizeY = GetTextureFloatAttribute(node, "sizeY", Default<TextureFilter>().sizeY, doc);
  filter->radius = GetTextureFloatAttribute(node, "radius", Default<TextureFilter>().radius, doc);
  auto validation = ValidateTextureFilterParams(filter->sizeX, filter->sizeY, filter->radius);
  if (validation.sizeXClamped) {
    ReportWarning(doc, node, "TextureFilter sizeX was clamped to the supported [0,100] range.");
  }
  if (validation.sizeYClamped) {
    ReportWarning(doc, node, "TextureFilter sizeY was clamped to the supported [0,100] range.");
  }
  if (validation.radiusClamped) {
    ReportWarning(doc, node, "TextureFilter radius was clamped to the supported [0,100] range.");
  }
  filter->sizeX = validation.params.sizeX;
  filter->sizeY = validation.params.sizeY;
  filter->radius = validation.params.radius;
  auto seed = Default<TextureFilter>().seed;
  auto* seedAttribute = node->findAttribute("seed");
  if (seedAttribute != nullptr && !seedAttribute->empty() &&
      !ParseTextureSeed(*seedAttribute, &seed)) {
    ReportWarning(doc, node, "TextureFilter seed must be an unsigned 32-bit integer; using 0.");
    seed = Default<TextureFilter>().seed;
  }
  filter->seed = seed;
  filter->clipToShape =
      GetBoolAttribute(node, "clipToShape", Default<TextureFilter>().clipToShape, doc);
  return filter;
}

static BlurFilter* ParseBlurFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<BlurFilter>(node, doc, NodeType::BlurFilter);
  if (!filter) {
    return nullptr;
  }
  filter->blurX = GetFloatAttribute(node, "blurX", Default<BlurFilter>().blurX, doc);
  filter->blurY = GetFloatAttribute(node, "blurY", Default<BlurFilter>().blurY, doc);
  filter->tileMode = GET_ENUM(node, "tileMode", "decal", doc, TileMode);
  return filter;
}

static DropShadowFilter* ParseDropShadowFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<DropShadowFilter>(node, doc, NodeType::DropShadowFilter);
  if (!filter) {
    return nullptr;
  }
  ParseShadowAttributes<DropShadowFilter>(node, doc, filter->offsetX, filter->offsetY,
                                          filter->blurX, filter->blurY, filter->color);
  filter->shadowOnly =
      GetBoolAttribute(node, "shadowOnly", Default<DropShadowFilter>().shadowOnly, doc);
  return filter;
}

static InnerShadowFilter* ParseInnerShadowFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<InnerShadowFilter>(node, doc, NodeType::InnerShadowFilter);
  if (!filter) {
    return nullptr;
  }
  ParseShadowAttributes<InnerShadowFilter>(node, doc, filter->offsetX, filter->offsetY,
                                           filter->blurX, filter->blurY, filter->color);
  filter->shadowOnly =
      GetBoolAttribute(node, "shadowOnly", Default<InnerShadowFilter>().shadowOnly, doc);
  return filter;
}

static BlendFilter* ParseBlendFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<BlendFilter>(node, doc, NodeType::BlendFilter);
  if (!filter) {
    return nullptr;
  }
  auto colorStr = GetAttribute(node, "color");
  if (!colorStr.empty()) {
    filter->color = GetColorAttribute(node, "color", doc);
  }
  filter->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  return filter;
}

static ColorMatrixFilter* ParseColorMatrixFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<ColorMatrixFilter>(node, doc, NodeType::ColorMatrixFilter);
  if (!filter) {
    return nullptr;
  }
  auto matrixStr = GetAttribute(node, "matrix");
  if (!matrixStr.empty()) {
    auto values = ParseFloatList(matrixStr);
    if (values.size() < 20) {
      ReportError(doc, node, "Invalid 'matrix' value (expected 20 numbers).");
    }
    for (size_t i = 0; i < std::min(values.size(), size_t(20)); i++) {
      filter->matrix[i] = values[i];
    }
  }
  return filter;
}

//==============================================================================
// Utility functions
//==============================================================================

static const std::string& GetAttribute(const DOMNode* node, const std::string& name,
                                       const std::string& defaultValue) {
  auto* value = node->findAttribute(name);
  return value ? *value : defaultValue;
}

static float GetFloatAttribute(const DOMNode* node, const std::string& name, float defaultValue,
                               PAGXDocument* doc) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return defaultValue;
  }
  char* endPtr = nullptr;
  float value = strtof(str->c_str(), &endPtr);
  if (endPtr == str->c_str()) {
    if (doc) {
      ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    }
    return defaultValue;
  }
  return value;
}

static int GetIntAttribute(const DOMNode* node, const std::string& name, int defaultValue,
                           PAGXDocument* doc) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return defaultValue;
  }
  char* endPtr = nullptr;
  errno = 0;
  long long value = strtoll(str->c_str(), &endPtr, 10);
  if (endPtr == str->c_str()) {
    if (doc) {
      ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    }
    return defaultValue;
  }
  if (errno == ERANGE || value < INT_MIN || value > INT_MAX) {
    if (doc) {
      ReportError(doc, node, "Value out of range for '" + name + "' attribute.");
    }
    return defaultValue;
  }
  return static_cast<int>(value);
}

static int64_t GetInt64Attribute(const DOMNode* node, const std::string& name, int64_t defaultValue,
                                 PAGXDocument* doc) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return defaultValue;
  }
  char* endPtr = nullptr;
  errno = 0;
  int64_t value = strtoll(str->c_str(), &endPtr, 10);
  if (endPtr == str->c_str() || *endPtr != '\0') {
    if (doc) {
      ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    }
    return defaultValue;
  }
  if (errno == ERANGE) {
    if (doc) {
      ReportError(doc, node, "Value out of range for '" + name + "' attribute.");
    }
    return defaultValue;
  }
  return value;
}

static bool GetBoolAttribute(const DOMNode* node, const std::string& name, bool defaultValue,
                             PAGXDocument* doc) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return defaultValue;
  }
  if (*str == "true" || *str == "1") {
    return true;
  }
  if (*str == "false" || *str == "0") {
    return false;
  }
  if (doc) {
    ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
  }
  return defaultValue;
}

static std::optional<float> GetOptionalFloatAttribute(const DOMNode* node, const std::string& name,
                                                      PAGXDocument* doc) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return std::nullopt;
  }
  char* endPtr = nullptr;
  float value = strtof(str->c_str(), &endPtr);
  if (endPtr == str->c_str()) {
    if (doc) {
      ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    }
    return std::nullopt;
  }
  return value;
}

static std::pair<float, float> ParseTwoFloats(const std::string& str, bool* outValid) {
  float first = 0;
  float second = 0;
  const char* ptr = str.c_str();
  const char* end = ptr + str.size();
  char* endPtr = nullptr;
  ptr = SkipWhitespaceAndComma(ptr, end);
  first = strtof(ptr, &endPtr);
  if (endPtr > ptr) {
    ptr = SkipWhitespaceAndComma(endPtr, end);
    second = strtof(ptr, &endPtr);
    if (outValid) {
      *outValid = (endPtr > ptr);
    }
  } else {
    if (outValid) {
      *outValid = false;
    }
  }
  return {first, second};
}

static Point ParsePoint(const std::string& str, bool* outValid) {
  auto [x, y] = ParseTwoFloats(str, outValid);
  return {x, y};
}

static Size ParseSize(const std::string& str, bool* outValid) {
  auto [width, height] = ParseTwoFloats(str, outValid);
  return {width, height};
}

static Rect ParseRect(const std::string& str, bool* outValid) {
  Rect rect = {};
  const char* ptr = str.c_str();
  const char* end = ptr + str.size();
  char* endPtr = nullptr;
  bool valid = true;
  ptr = SkipWhitespaceAndComma(ptr, end);
  rect.x = strtof(ptr, &endPtr);
  if (endPtr > ptr) {
    ptr = SkipWhitespaceAndComma(endPtr, end);
    rect.y = strtof(ptr, &endPtr);
  }
  if (endPtr > ptr) {
    ptr = SkipWhitespaceAndComma(endPtr, end);
    rect.width = strtof(ptr, &endPtr);
  }
  if (endPtr > ptr) {
    ptr = SkipWhitespaceAndComma(endPtr, end);
    rect.height = strtof(ptr, &endPtr);
    if (endPtr <= ptr) {
      valid = false;
    }
  } else {
    valid = false;
  }
  if (outValid) {
    *outValid = valid;
  }
  return rect;
}

template <typename T, typename Parser>
static T GetParsedAttribute(const DOMNode* node, const char* name, T defaultValue,
                            PAGXDocument* doc, Parser parser) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return defaultValue;
  }
  bool valid = false;
  auto result = parser(*str, &valid);
  if (!valid) {
    ReportError(doc, node,
                "Invalid value '" + *str + "' for '" + std::string(name) + "' attribute.");
    return defaultValue;
  }
  return result;
}

static Point GetPointAttribute(const DOMNode* node, const char* name, Point defaultValue,
                               PAGXDocument* doc) {
  return GetParsedAttribute(node, name, defaultValue, doc, ParsePoint);
}

static Size GetSizeAttribute(const DOMNode* node, const char* name, Size defaultValue,
                             PAGXDocument* doc) {
  return GetParsedAttribute(node, name, defaultValue, doc, ParseSize);
}

static Rect GetRectAttribute(const DOMNode* node, const char* name, Rect defaultValue,
                             PAGXDocument* doc) {
  return GetParsedAttribute(node, name, defaultValue, doc, ParseRect);
}

static Color GetColorAttribute(const DOMNode* node, const char* name, PAGXDocument* doc) {
  auto* str = node->findAttribute(name);
  if (!str || str->empty()) {
    return {};
  }
  bool valid = false;
  auto result = ParseColor(*str, &valid);
  if (!valid) {
    ReportError(doc, node,
                "Invalid value '" + *str + "' for '" + std::string(name) + "' attribute.");
  }
  return result;
}

//==============================================================================
// Public API implementation
//==============================================================================

std::shared_ptr<PAGXDocument> PAGXImporter::FromFile(const std::string& filePath) {
  std::ifstream file(filePath, std::ios::binary | std::ios::ate);
  if (!file) {
    return nullptr;
  }
  auto fileSize = file.tellg();
  if (fileSize <= 0) {
    return nullptr;
  }
  file.seekg(0, std::ios::beg);
  std::string content;
  content.resize(static_cast<size_t>(fileSize));
  if (!file.read(&content[0], fileSize)) {
    return nullptr;
  }

  auto doc = FromXML(content);
  if (doc != nullptr) {
    doc->sourceDirectory = GetImportSourceDirectory(filePath);
    ResolveImportResources(doc.get(), doc->sourceDirectory);
  }
  return doc;
}

std::shared_ptr<PAGXDocument> PAGXImporter::FromXML(const std::string& xmlContent) {
  return FromXML(reinterpret_cast<const uint8_t*>(xmlContent.data()), xmlContent.size());
}

static bool ValidateLayerSources(PAGXDocument* doc, const DOMNode* node,
                                 const std::unordered_set<std::string>& compositionIds) {
  if (node->name == "svg" || node->name == "html") {
    return true;
  }
  if (node->name == "Layer" && ImportSourcesConflict(!GetAttribute(node, "composition").empty(),
                                                     !GetAttribute(node, "import").empty())) {
    ReportError(doc, node, "Layer cannot declare both 'composition' and 'import' sources.");
    return false;
  }
  auto composition = GetAttribute(node, "composition");
  if (node->name == "Layer" && !composition.empty() && composition[0] == '@' &&
      compositionIds.find(composition.substr(1)) == compositionIds.end()) {
    ReportError(doc, node, "Resource '" + composition + "' not found for 'composition' attribute.");
    return false;
  }
  for (auto child = node->firstChild; child != nullptr; child = child->nextSibling) {
    if (child->type == DOMNodeType::Element &&
        !ValidateLayerSources(doc, child.get(), compositionIds)) {
      return false;
    }
  }
  return true;
}

std::shared_ptr<PAGXDocument> PAGXImporter::ParseXML(const uint8_t* data, size_t length,
                                                     bool structuralErrorsAreFatal) {
  auto dom = XMLDOM::Make(data, length);
  if (!dom) {
    return nullptr;
  }
  auto root = dom->getRootNode();
  if (!root || root->name != "pagx") {
    return nullptr;
  }
  auto doc = std::shared_ptr<PAGXDocument>(new PAGXDocument());
  ParseDocument(root.get(), doc.get());
  std::unordered_set<std::string> compositionIds = {};
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == NodeType::Composition && !node->id.empty()) {
      compositionIds.insert(node->id);
    }
  }
  bool valid = ValidateLayerSources(doc.get(), root.get(), compositionIds);
  if (!valid && structuralErrorsAreFatal) {
    return nullptr;
  }
  return doc;
}

std::shared_ptr<PAGXDocument> PAGXImporter::FromXML(const uint8_t* data, size_t length) {
  return ParseXML(data, length, true);
}

std::shared_ptr<PAGXDocument> PAGXImporter::FromXMLWithDiagnostics(const std::string& xmlContent) {
  return FromXMLWithDiagnostics(reinterpret_cast<const uint8_t*>(xmlContent.data()),
                                xmlContent.size());
}

std::shared_ptr<PAGXDocument> PAGXImporter::FromXMLWithDiagnostics(const uint8_t* data,
                                                                   size_t length) {
  return ParseXML(data, length, false);
}

// Matches one number token of the XSD RectType pattern `-?[0-9]*\.?[0-9]+`: an optional minus,
// digits with an optional fractional part, and no exponent, hex prefix, plus sign or whitespace.
// Returns the end of the token, or nullptr when the text at ptr is not such a number.
static const char* ScanRectTypeNumber(const char* ptr, const char* end) {
  if (ptr < end && *ptr == '-') {
    ++ptr;
  }
  const char* integerStart = ptr;
  while (ptr < end && *ptr >= '0' && *ptr <= '9') {
    ++ptr;
  }
  bool hasIntegerDigits = ptr > integerStart;
  if (ptr < end && *ptr == '.') {
    ++ptr;
    const char* fractionStart = ptr;
    while (ptr < end && *ptr >= '0' && *ptr <= '9') {
      ++ptr;
    }
    if (ptr == fractionStart) {
      return nullptr;
    }
  } else if (!hasIntegerDigits) {
    return nullptr;
  }
  return ptr;
}

// Strictly parses four comma-separated numbers, accepting exactly the lexical space of the XSD
// RectType. strtof alone is wider than the schema (it also takes exponents, hex floats and leading
// whitespace), which would render a document that `pagx verify` rejects. Only the text format is
// checked here; the numeric rule lives in IsValidOutputBounds().
static bool ParseOutputBounds(const std::string& str, Rect* rect) {
  const char* ptr = str.c_str();
  const char* end = ptr + str.size();
  float* fields[] = {&rect->x, &rect->y, &rect->width, &rect->height};
  for (auto* field : fields) {
    if (field != fields[0]) {
      if (ptr == end || *ptr != ',') {
        return false;
      }
      ++ptr;
    }
    const char* tokenStart = ptr;
    ptr = ScanRectTypeNumber(ptr, end);
    if (ptr == nullptr) {
      return false;
    }
    char* endPtr = nullptr;
    *field = strtof(tokenStart, &endPtr);
    if (endPtr != ptr) {
      return false;
    }
  }
  return ptr == end;
}

// Parses the paired root attributes that declare the document's default static output view. An
// authored text that fails to parse stays on the document so export can replay it, and the
// diagnostic is recorded in document->errors so consumers reject the document instead of silently
// rendering the whole canvas.
static void ParseOutputView(const DOMNode* root, PAGXDocument* doc) {
  std::optional<std::string> declaredTargetLayer = std::nullopt;
  std::optional<std::string> declaredOutputBounds = std::nullopt;
  for (const auto& attribute : root->attributes) {
    if (attribute.name == "targetLayer") {
      declaredTargetLayer = attribute.value;
    } else if (attribute.name == "outputBounds") {
      declaredOutputBounds = attribute.value;
    }
  }
  // Keep the authored text until the pair parses cleanly: the exporter replays it verbatim so an
  // invalid declaration survives a round trip instead of degrading into a whole-canvas document.
  OutputViewDeclarationAccess::SetDeclared(doc, declaredTargetLayer, declaredOutputBounds);
  if (!declaredTargetLayer.has_value() && !declaredOutputBounds.has_value()) {
    return;
  }
  if (declaredTargetLayer.has_value() != declaredOutputBounds.has_value()) {
    ReportError(doc, root,
                "The 'targetLayer' and 'outputBounds' attributes must be specified together.");
    return;
  }
  const auto& targetAttr = *declaredTargetLayer;
  const auto& boundsAttr = *declaredOutputBounds;
  bool targetValid = targetAttr.size() >= 2 && targetAttr[0] == '@';
  Rect bounds = {};
  bool boundsValid = ParseOutputBounds(boundsAttr, &bounds) && IsValidOutputBounds(bounds);
  if (!targetValid) {
    ReportError(doc, root,
                "Invalid value '" + targetAttr +
                    "' for 'targetLayer' attribute. Expected a Layer reference '@id'.");
  }
  if (!boundsValid) {
    ReportError(doc, root,
                "Invalid value '" + boundsAttr + "' for 'outputBounds' attribute. Expected " +
                    OutputBoundsRequirement() + ".");
  }
  // Keep whichever attribute parsed so ResolveOutputView() blames the attribute that actually
  // failed instead of blaming the one that was never reached.
  if (targetValid) {
    doc->targetLayerId = targetAttr.substr(1);
  }
  if (boundsValid) {
    doc->outputBounds = bounds;
  }
  if (!targetValid || !boundsValid) {
    return;
  }
  OutputViewDeclarationAccess::SetDeclared(doc, std::nullopt, std::nullopt);
}

static void ParseDocument(const DOMNode* root, PAGXDocument* doc) {
  doc->width = GetFloatAttribute(root, "width", 0, doc);
  doc->height = GetFloatAttribute(root, "height", 0, doc);
  ParseOutputView(root, doc);
  ParseCustomData(root, doc);
  gPendingMaskRefs.clear();

  // First pass: Parse Resources.
  auto child = root->getFirstChild("Resources");
  if (child) {
    ParseResources(child.get(), doc);
  }

  auto viewModelAttr = GetAttribute(root, "viewModel");
  if (!viewModelAttr.empty() && viewModelAttr[0] == '@') {
    doc->viewModel = doc->findNode<ViewModel>(viewModelAttr.substr(1));
    if (!doc->viewModel)
      ReportError(doc, root,
                  "Resource '" + viewModelAttr + "' not found for 'viewModel' attribute.");
  }

  // Second pass: Parse Layers.
  child = root->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "Layer") {
        auto layer = ParseLayer(child.get(), doc);
        if (layer) {
          doc->layers.push_back(layer);
        }
      } else if (child->name == "Animations") {
        ParseAnimations(child.get(), &doc->animations, doc);
      } else if (child->name == "DataBind") {
        auto bind = ParseDataBind(child.get(), doc);
        if (bind) doc->dataBinds.push_back(bind);
      } else if (child->name != "Resources") {
        ReportError(
            doc, child.get(),
            "Element '" + child->name +
                "' is not allowed in 'pagx'. Expected: Resources, Layer, Animations, DataBind.");
      }
    }
    child = child->nextSibling;
  }

  // Third pass: resolve any forward `mask="@id"` references now that every Layer id is in nodeMap.
  for (const auto& pending : gPendingMaskRefs) {
    auto* maskLayer = doc->findNode<Layer>(pending.maskId);
    if (maskLayer) {
      pending.owner->mask = maskLayer;
    } else {
      ReportError(doc, pending.node,
                  "Resource '@" + pending.maskId + "' not found for 'mask' attribute.");
    }
  }
  gPendingMaskRefs.clear();

  // Resolve the target view only after every Layer id is registered, so forward references work.
  if (!doc->targetLayerId.empty() && doc->outputBounds.has_value()) {
    const Layer* targetLayer = nullptr;
    std::string viewError;
    if (ResolveOutputView(doc, &targetLayer, &viewError) == OutputViewStatus::Invalid) {
      ReportError(doc, root, viewError);
    }
  }
}

// Splits a comma-joined enum "options" attribute, honoring backslash escapes produced on export:
// "\\" decodes to a literal backslash and "\," to a literal comma, so an option value containing a
// comma round-trips correctly. A token is emitted on every comma boundary regardless of whether it
// is empty, so empty option values are preserved and option indices stay aligned with export. An
// empty options string yields no options (not a single empty one).
static std::vector<std::string> SplitEnumOptions(const std::string& optionsStr) {
  std::vector<std::string> options;
  std::string current;
  bool escaped = false;
  bool inList = false;
  for (char c : optionsStr) {
    inList = true;
    if (escaped) {
      current += c;
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == ',') {
      options.push_back(current);
      current.clear();
    } else {
      current += c;
    }
  }
  if (inList) options.push_back(current);
  return options;
}

static ViewModel* ParseViewModel(const DOMNode* node, PAGXDocument* doc) {
  auto vm = makeNodeFromXML<ViewModel>(node, doc);
  if (!vm) return nullptr;
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element && child->name == "Property") {
      auto prop = makeNodeFromXML<ViewModelProperty>(child.get(), doc);
      if (prop) {
        prop->name = GetAttribute(child.get(), "name");
        auto typeStr = GetAttribute(child.get(), "type");
        if (typeStr == "Number" || typeStr == "number") {
          prop->propertyType = ViewModelPropertyType::Number;
          prop->defaultNumber = GetFloatAttribute(child.get(), "default", prop->defaultNumber, doc);
        } else if (typeStr == "String" || typeStr == "string") {
          prop->propertyType = ViewModelPropertyType::String;
          prop->defaultString = GetAttribute(child.get(), "default");
        } else if (typeStr == "Boolean" || typeStr == "boolean") {
          prop->propertyType = ViewModelPropertyType::Boolean;
          prop->defaultBoolean =
              GetBoolAttribute(child.get(), "default", prop->defaultBoolean, doc);
        } else if (typeStr == "Color" || typeStr == "color") {
          prop->propertyType = ViewModelPropertyType::Color;
          prop->defaultColor = GetColorAttribute(child.get(), "default", doc);
        } else if (typeStr == "Image" || typeStr == "image") {
          prop->propertyType = ViewModelPropertyType::Image;
          auto imageAttr = GetAttribute(child.get(), "default");
          if (!imageAttr.empty()) {
            if (imageAttr[0] == '@') {
              prop->defaultImage = doc->findNode<Image>(imageAttr.substr(1));
              if (!prop->defaultImage) {
                ReportError(doc, child.get(),
                            "Resource '" + imageAttr + "' not found for 'default' attribute.");
              }
            } else {
              ReportError(doc, child.get(),
                          "Image 'default' must reference an Image resource by id (e.g. "
                          "\"@imageId\"), got '" +
                              imageAttr + "'.");
            }
          }
        } else if (typeStr == "ViewModel" || typeStr == "viewModel") {
          prop->propertyType = ViewModelPropertyType::ViewModel;
        } else if (typeStr == "Enum" || typeStr == "enum") {
          prop->propertyType = ViewModelPropertyType::Enum;
          prop->defaultEnum = GetIntAttribute(child.get(), "default", prop->defaultEnum, doc);
        } else if (typeStr == "Trigger" || typeStr == "trigger") {
          prop->propertyType = ViewModelPropertyType::Trigger;
        } else {
          ReportError(doc, child.get(), "Invalid value '" + typeStr + "' for 'type' attribute.");
        }
        if (prop->propertyType == ViewModelPropertyType::Number) {
          prop->minValue = GetOptionalFloatAttribute(child.get(), "min", doc);
          prop->maxValue = GetOptionalFloatAttribute(child.get(), "max", doc);
        }
        auto optionsStr = GetAttribute(child.get(), "options");
        if (!optionsStr.empty()) {
          prop->enumOptions = SplitEnumOptions(optionsStr);
        }
        // An out-of-range Enum default would otherwise be silently accepted and dereference past
        // the option list at runtime. With no options the default is unconstrained, so skip the
        // check: the exporter omits both the option list and a zero default, and re-importing that
        // output must not raise a spurious error.
        if (prop->propertyType == ViewModelPropertyType::Enum) {
          auto optionCount = static_cast<int>(prop->enumOptions.size());
          if (optionCount > 0 && (prop->defaultEnum < 0 || prop->defaultEnum >= optionCount)) {
            ReportError(doc, child.get(),
                        "Enum 'default' index " + std::to_string(prop->defaultEnum) +
                            " is out of range for " + std::to_string(optionCount) + " option(s).");
            prop->defaultEnum = prop->defaultEnum < 0 ? 0 : optionCount - 1;
          }
        }
        auto converterId = GetAttribute(child.get(), "dataConverter");
        if (!converterId.empty() && converterId[0] == '@') {
          prop->dataConverter = doc->findNode<DataConverter>(converterId.substr(1));
          if (!prop->dataConverter)
            ReportError(doc, child.get(),
                        "Resource '" + converterId + "' not found for 'dataConverter' attribute.");
        }
        if (prop->propertyType == ViewModelPropertyType::ViewModel) {
          auto vmRef = GetAttribute(child.get(), "viewModelRef");
          if (!vmRef.empty() && vmRef[0] == '@') {
            prop->viewModelRef = doc->findNode<ViewModel>(vmRef.substr(1));
            if (!prop->viewModelRef)
              ReportError(doc, child.get(),
                          "Resource '" + vmRef + "' not found for 'viewModelRef' attribute.");
          }
        }
        // A property name is the key used to resolve DataBind sources and typed accessors, so an
        // empty or duplicate name would make the schema ambiguous. Report and skip such properties
        // rather than letting a later one silently shadow an earlier one.
        if (prop->name.empty()) {
          ReportError(doc, child.get(), "ViewModel 'Property' is missing a non-empty 'name'.");
        } else {
          bool duplicate = false;
          for (auto* existing : vm->properties) {
            if (existing != nullptr && existing->name == prop->name) {
              duplicate = true;
              break;
            }
          }
          if (duplicate) {
            ReportError(doc, child.get(),
                        "Duplicate ViewModel property name '" + prop->name + "' is ignored.");
          } else {
            vm->properties.push_back(prop);
          }
        }
      }
    } else if (child->type == DOMNodeType::Element) {
      ReportError(
          doc, child.get(),
          "Element '" + child->name + "' is not allowed in 'ViewModel'. Expected: Property.");
    }
    child = child->nextSibling;
  }
  return vm;
}

static DataBind* ParseDataBind(const DOMNode* node, PAGXDocument* doc) {
  auto bind = makeNodeFromXML<DataBind>(node, doc);
  if (!bind) return nullptr;
  bind->source = GetAttribute(node, "source");
  bind->target = GetAttribute(node, "target");
  bind->channel = GetAttribute(node, "channel");
  if (bind->source.empty()) {
    ReportError(doc, node, "DataBind requires a non-empty 'source' attribute.");
  }
  if (bind->target.empty()) {
    ReportError(doc, node, "DataBind requires a non-empty 'target' attribute.");
  }
  if (bind->channel.empty()) {
    ReportError(doc, node, "DataBind requires a non-empty 'channel' attribute.");
  }
  auto directionStr = GetAttribute(node, "direction");
  if (!directionStr.empty()) {
    if (directionStr == "ToTarget") {
      bind->direction = DataBindDirection::ToTarget;
    } else if (directionStr == "ToSource") {
      bind->direction = DataBindDirection::ToSource;
    } else if (directionStr == "TwoWay") {
      bind->direction = DataBindDirection::TwoWay;
    } else if (directionStr == "Once") {
      bind->direction = DataBindDirection::Once;
    } else {
      ReportError(doc, node, "Invalid value '" + directionStr + "' for 'direction' attribute.");
    }
  }
  return bind;
}

static DataConverter* ParseDataConverter(const DOMNode* node, PAGXDocument* doc) {
  auto converter = makeNodeFromXML<DataConverter>(node, doc);
  if (!converter) return nullptr;
  converter->converterType = GetAttribute(node, "type");
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element && child->name == "Param") {
      auto name = GetAttribute(child.get(), "name");
      auto value = GetAttribute(child.get(), "value");
      if (!name.empty()) {
        converter->params[name] = value;
      } else {
        ReportError(doc, child.get(), "Param requires a non-empty 'name' attribute.");
      }
    } else if (child->type == DOMNodeType::Element) {
      ReportError(
          doc, child.get(),
          "Element '" + child->name + "' is not allowed in 'DataConverter'. Expected: Param.");
    }
    child = child->nextSibling;
  }
  return converter;
}

}  // namespace pagx
