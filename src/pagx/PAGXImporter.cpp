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
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/BrightnessContrastFilter.h"
#include "pagx/nodes/BulgeFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/CornerPinFilter.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/DataConverter.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DisplacementMapFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/GlowFilter.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/HueSaturationFilter.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LevelsIndividualFilter.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MaskPath.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/MosaicFilter.h"
#include "pagx/nodes/MotionTileFilter.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialBlurFilter.h"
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
#include "pagx/nodes/StrokeLayerStyle.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TransitionCondition.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Color.h"
#include "pagx/types/Matrix3D.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/StringParser.h"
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
static Color ParseColor(const std::string& str, bool* outValid = nullptr);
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
static void ParseMaskPaths(const DOMNode* node, Layer* layer, PAGXDocument* doc);
static MaskPath* ParseMaskPath(const DOMNode* node, PAGXDocument* doc);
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
static StrokeLayerStyle* ParseStrokeLayerStyle(const DOMNode* node, PAGXDocument* doc);
static GradientOverlayStyle* ParseGradientOverlayStyle(const DOMNode* node, PAGXDocument* doc);
static OuterGlowStyle* ParseOuterGlowStyle(const DOMNode* node, PAGXDocument* doc);
static InnerShadowStyle* ParseInnerShadowStyle(const DOMNode* node, PAGXDocument* doc);
static BackgroundBlurStyle* ParseBackgroundBlurStyle(const DOMNode* node, PAGXDocument* doc);
static BlurFilter* ParseBlurFilter(const DOMNode* node, PAGXDocument* doc);
static DropShadowFilter* ParseDropShadowFilter(const DOMNode* node, PAGXDocument* doc);
static InnerShadowFilter* ParseInnerShadowFilter(const DOMNode* node, PAGXDocument* doc);
static BlendFilter* ParseBlendFilter(const DOMNode* node, PAGXDocument* doc);
static ColorMatrixFilter* ParseColorMatrixFilter(const DOMNode* node, PAGXDocument* doc);
static NoiseStyle* ParseNoiseStyle(const DOMNode* node, PAGXDocument* doc);
static NoiseFilter* ParseNoiseFilter(const DOMNode* node, PAGXDocument* doc);
static MotionTileFilter* ParseMotionTileFilter(const DOMNode* node, PAGXDocument* doc);
static LevelsIndividualFilter* ParseLevelsIndividualFilter(const DOMNode* node, PAGXDocument* doc);
static CornerPinFilter* ParseCornerPinFilter(const DOMNode* node, PAGXDocument* doc);
static BulgeFilter* ParseBulgeFilter(const DOMNode* node, PAGXDocument* doc);
static GlowFilter* ParseGlowFilter(const DOMNode* node, PAGXDocument* doc);
static DisplacementMapFilter* ParseDisplacementMapFilter(const DOMNode* node, PAGXDocument* doc);
static RadialBlurFilter* ParseRadialBlurFilter(const DOMNode* node, PAGXDocument* doc);
static MosaicFilter* ParseMosaicFilter(const DOMNode* node, PAGXDocument* doc);
static BrightnessContrastFilter* ParseBrightnessContrastFilter(const DOMNode* node,
                                                               PAGXDocument* doc);
static HueSaturationFilter* ParseHueSaturationFilter(const DOMNode* node, PAGXDocument* doc);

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

// Displacement map layer references follow the same forward-reference pattern as masks: the map
// layer often appears later in the tree, so unresolved ids are collected and fixed up after the
// full parse (see ParseDocument's resolution pass).
struct PendingDisplacementMapRef {
  DisplacementMapFilter* owner = nullptr;
  std::string mapId = {};
  const DOMNode* node = nullptr;
};
static std::vector<PendingDisplacementMapRef> gPendingDisplacementMapRefs = {};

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
static T* makeNodeFromXML(const DOMNode* xmlNode, PAGXDocument* doc) {
  auto id = GetAttribute(xmlNode, "id");
  // If a node with this ID was pre-registered, reuse it instead of creating a duplicate.
  auto* existing = id.empty() ? nullptr : doc->findNode(id);
  if (existing) {
    ParseCustomData(xmlNode, existing);
    existing->sourceLine = xmlNode->line;
    return static_cast<T*>(existing);
  }
  auto* node = doc->makeNode<T>(id);
  if (node) {
    ParseCustomData(xmlNode, node);
    node->sourceLine = xmlNode->line;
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
  const char* cstr = str->c_str();
  // Reject leading whitespace, sign, and hex prefix; strtof would otherwise accept them.
  char first = cstr[0];
  if (first == ' ' || first == '\t' || first == '+' || first == '-') {
    ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    return;
  }
  if (first == '0' && (cstr[1] == 'x' || cstr[1] == 'X')) {
    ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    return;
  }
  char* endPtr = nullptr;
  float value = strtof(cstr, &endPtr);
  if (endPtr == cstr || !std::isfinite(value) || value < 0) {
    ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    return;
  }
  if (*endPtr == '%') {
    if (endPtr[1] != '\0') {
      ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
      return;
    }
    *outPercent = value;
    return;
  }
  if (*endPtr != '\0') {
    ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    return;
  }
  *outAbsolute = value;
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
    if (ParseFloatList(matrixStr).size() < 6) {
      ReportError(doc, node, "Invalid value '" + matrixStr + "' for 'matrix' attribute.");
    } else {
      layer->matrix = MatrixFromString(matrixStr);
    }
  }
  auto matrix3DStr = GetAttribute(node, "matrix3D");
  if (!matrix3DStr.empty()) {
    auto floats = ParseFloatList(matrix3DStr);
    if (floats.size() == 16) {
      memcpy(layer->matrix3D.values, floats.data(), 16 * sizeof(float));
    } else {
      ReportError(doc, node, "Invalid 'matrix3D' value (expected 16 numbers).");
    }
  }
  layer->preserve3D = GetBoolAttribute(node, "preserve3D", Default<Layer>().preserve3D, doc);
  auto anchorStr = GetAttribute(node, "anchor");
  if (!anchorStr.empty()) {
    layer->anchor = ParsePoint(anchorStr);
  }
  layer->rotation = GetFloatAttribute(node, "rotation", Default<Layer>().rotation, doc);
  auto scaleStr = GetAttribute(node, "scale");
  if (!scaleStr.empty()) {
    layer->scale = ParsePoint(scaleStr);
  }
  // Per-axis spellings of the same 2D transform; when both forms are present the per-axis one wins.
  layer->rotation = GetFloatAttribute(node, "rotationZ", layer->rotation, doc);
  layer->scale.x = GetFloatAttribute(node, "scaleX", layer->scale.x, doc);
  layer->scale.y = GetFloatAttribute(node, "scaleY", layer->scale.y, doc);
  layer->skew = GetFloatAttribute(node, "skew", Default<Layer>().skew, doc);
  layer->skewAxis = GetFloatAttribute(node, "skewAxis", Default<Layer>().skewAxis, doc);
  layer->startTime = GetFloatAttribute(node, "startTime", Default<Layer>().startTime, doc);
  layer->timeScale = GetFloatAttribute(node, "timeScale", Default<Layer>().timeScale, doc);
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
    layer->composition = doc->findNode<Composition>(compositionAttr.substr(1));
    if (!layer->composition) {
      ReportError(doc, node,
                  "Resource '" + compositionAttr + "' not found for 'composition' attribute.");
    }
  } else if (!compositionAttr.empty()) {
    layer->compositionFilePath = compositionAttr;
  }
  layer->timelines.clear();
  layer->vmContext = GetAttribute(node, "vmContext");
  auto roleStr = GetAttribute(node, "role");
  if (!roleStr.empty()) {
    if (!IsValidLayerRoleString(roleStr)) {
      ReportError(doc, node,
                  "Invalid value '" + roleStr +
                      "' for 'role' attribute. Expected: none, slot or "
                      "hotspot.");
    } else {
      layer->role = LayerRoleFromString(roleStr);
    }
  }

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
    if (current->name == "maskPaths") {
      ParseMaskPaths(current.get(), layer, doc);
      continue;
    }
    if (current->name == "MaskPath") {
      auto maskPath = ParseMaskPath(current.get(), doc);
      if (maskPath) {
        layer->maskPaths.push_back(maskPath);
      }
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
                    " BlendFilter, ColorMatrixFilter, NoiseFilter.");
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

static MaskPath* ParseMaskPath(const DOMNode* node, PAGXDocument* doc) {
  auto maskPath = makeNodeFromXML<MaskPath>(node, doc);
  if (!maskPath) {
    return nullptr;
  }
  auto pathAttr = GetAttribute(node, "path");
  if (!pathAttr.empty() && pathAttr[0] == '@') {
    maskPath->path = doc->findNode<PathData>(pathAttr.substr(1));
    if (!maskPath->path) {
      ReportError(doc, node, "Resource '" + pathAttr + "' not found for 'path' attribute.");
    }
  }
  maskPath->maskMode = GET_ENUM(node, "maskMode", "add", doc, MaskMode);
  maskPath->inverted = GetBoolAttribute(node, "inverted", Default<MaskPath>().inverted, doc);
  maskPath->feather = GetPointAttribute(node, "feather", Default<MaskPath>().feather, doc);
  maskPath->opacity = GetFloatAttribute(node, "opacity", Default<MaskPath>().opacity, doc);
  maskPath->expansion = GetFloatAttribute(node, "expansion", Default<MaskPath>().expansion, doc);
  return maskPath;
}

static void ParseMaskPaths(const DOMNode* node, Layer* layer, PAGXDocument* doc) {
  auto child = node->firstChild;
  while (child) {
    auto current = child;
    child = child->nextSibling;
    if (current->type != DOMNodeType::Element) {
      continue;
    }
    auto maskPath = ParseMaskPath(current.get(), doc);
    if (maskPath) {
      layer->maskPaths.push_back(maskPath);
    } else {
      ReportError(doc, current.get(),
                  "Element '" + current->name + "' is not allowed in 'maskPaths'.");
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
                      " InnerShadowFilter, BlendFilter, ColorMatrixFilter, NoiseFilter.");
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
  if (node->name == "StrokeLayerStyle") {
    return ParseStrokeLayerStyle(node, doc);
  }
  if (node->name == "GradientOverlayStyle") {
    return ParseGradientOverlayStyle(node, doc);
  }
  if (node->name == "OuterGlowStyle") {
    return ParseOuterGlowStyle(node, doc);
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
  if (node->name == "MotionTileFilter") {
    return ParseMotionTileFilter(node, doc);
  }
  if (node->name == "LevelsIndividualFilter") {
    return ParseLevelsIndividualFilter(node, doc);
  }
  if (node->name == "CornerPinFilter") {
    return ParseCornerPinFilter(node, doc);
  }
  if (node->name == "BulgeFilter") {
    return ParseBulgeFilter(node, doc);
  }
  if (node->name == "GlowFilter") {
    return ParseGlowFilter(node, doc);
  }
  if (node->name == "DisplacementMapFilter") {
    return ParseDisplacementMapFilter(node, doc);
  }
  if (node->name == "RadialBlurFilter") {
    return ParseRadialBlurFilter(node, doc);
  }
  if (node->name == "BrightnessContrastFilter") {
    return ParseBrightnessContrastFilter(node, doc);
  }
  if (node->name == "HueSaturationFilter") {
    return ParseHueSaturationFilter(node, doc);
  }
  if (node->name == "MosaicFilter") {
    return ParseMosaicFilter(node, doc);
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
      // Inline path data
      path->data = doc->makeNode<PathData>();
      path->data->sourceLine = node->line;
      *path->data = PathDataFromSVGString(dataAttr);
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
  text->tracking = GetFloatAttribute(node, "tracking", Default<Text>().tracking, doc);
  text->baselineShift =
      GetFloatAttribute(node, "baselineShift", Default<Text>().baselineShift, doc);
  text->firstBaseLine =
      GetFloatAttribute(node, "firstBaseLine", Default<Text>().firstBaseLine, doc);
  text->backgroundColor = GetColorAttribute(node, "backgroundColor", doc);
  text->backgroundAlpha =
      GetFloatAttribute(node, "backgroundAlpha", Default<Text>().backgroundAlpha, doc);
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
  modifier->trackingBefore =
      GetFloatAttribute(node, "trackingBefore", Default<TextModifier>().trackingBefore, doc);
  modifier->trackingAfter =
      GetFloatAttribute(node, "trackingAfter", Default<TextModifier>().trackingAfter, doc);
  modifier->trackingJustify =
      GetFloatAttribute(node, "trackingJustify", Default<TextModifier>().trackingJustify, doc);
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
      textPath->path->sourceLine = node->line;
      *textPath->path = PathDataFromSVGString(pathAttr);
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
  auto imageAttr = GetAttribute(node, "image");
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
  auto source = GetAttribute(node, "source");
  auto data = DecodeBase64DataURI(source);
  if (data) {
    image->data = data;
  } else {
    image->filePath = source;
  }
  // Sequence structure attributes (spec 6.6.1, design decision 5: XML keeps the structure;
  // the frame container rides the binary ImageTable / the base64 source on the internal hop).
  auto sequence = GetAttribute(node, "sequence");
  if (sequence == "video") {
    image->isSequence = true;
    image->sequenceMediaType = 2;
  } else if (sequence == "bitmap") {
    image->isSequence = true;
    image->sequenceMediaType = 3;
  }
  if (image->isSequence) {
    image->sequenceFrameRate =
        GetFloatAttribute(node, "frameRate", Default<Image>().sequenceFrameRate, doc);
    image->sequenceFrameCount = static_cast<uint32_t>(
        GetInt64Attribute(node, "frames", Default<Image>().sequenceFrameCount, doc));
  }
  return image;
}

static PathData* ParsePathData(const DOMNode* node, PAGXDocument* doc) {
  auto pathData = makeNodeFromXML<PathData>(node, doc);
  if (!pathData) {
    return nullptr;
  }
  auto data = GetAttribute(node, "data");
  if (!data.empty()) {
    *pathData = PathDataFromSVGString(data);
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
  // The audio track (spec 3.4): an AAC stream in an MP4 container, carried as a data URI.
  auto audio = GetAttribute(node, "audio");
  if (audio.rfind("data:audio/mp4;base64,", 0) == 0) {
    comp->audioData = DecodeBase64DataURI(audio);
  }
  comp->audioStartTime =
      GetFloatAttribute(node, "audioStartTime", Default<Composition>().audioStartTime, doc);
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
  ReportError(doc, node, "Invalid interpolation value '" + value + "'.");
  return KeyframeInterpolationType::Linear;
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
  char* endPtr = nullptr;
  float result = strtof(value.c_str(), &endPtr);
  if (endPtr == value.c_str() || *endPtr != '\0' || !std::isfinite(result)) {
    ReportError(doc, node, "Invalid float keyframe value '" + value + "'.");
    return 0.0f;
  }
  return result;
}

template <>
bool ParseTypedValue<bool>(const std::string& value, PAGXDocument* doc, const DOMNode* node) {
  if (value == "true" || value == "1") {
    return true;
  }
  if (value == "false" || value == "0") {
    return false;
  }
  ReportError(doc, node, "Invalid bool keyframe value '" + value + "'.");
  return false;
}

template <>
int ParseTypedValue<int>(const std::string& value, PAGXDocument* doc, const DOMNode* node) {
  char* endPtr = nullptr;
  long result = std::strtol(value.c_str(), &endPtr, 10);
  if (endPtr == value.c_str() || *endPtr != '\0') {
    ReportError(doc, node, "Invalid int keyframe value '" + value + "'.");
    return 0;
  }
  if (result < INT_MIN || result > INT_MAX) {
    ReportError(doc, node, "Int keyframe value '" + value + "' out of range.");
    return 0;
  }
  return static_cast<int>(result);
}

template <>
std::string ParseTypedValue<std::string>(const std::string& value, PAGXDocument*, const DOMNode*) {
  return value;
}

template <>
Matrix3D ParseTypedValue<Matrix3D>(const std::string& value, PAGXDocument* doc,
                                   const DOMNode* node) {
  auto values = ParseFloatList(value);
  if (values.size() != 16) {
    ReportError(doc, node, "Invalid matrix3D keyframe value '" + value + "'. Expected 16 floats.");
    return Matrix3D();
  }
  return Matrix3DFromString(value);
}

template <>
PathData* ParseTypedValue<PathData*>(const std::string& value, PAGXDocument* doc,
                                     const DOMNode* node) {
  if (value.empty() || value[0] != '@') {
    ReportError(doc, node, "Invalid path keyframe value '" + value + "'. Expected: @id.");
    return nullptr;
  }
  auto* pathData = doc->findNode<PathData>(value.substr(1));
  if (pathData == nullptr) {
    ReportError(doc, node, "Resource '" + value + "' not found for path keyframe value.");
  }
  return pathData;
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
    // before the numeric probes; integer before float (every integer also parses as a float); and
    // string is the final catch-all that always succeeds.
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
    } else if (LooksLikeInteger(firstValue)) {
      type = "int";
    } else if (LooksLikeFloat(firstValue)) {
      type = "float";
    } else {
      type = "string";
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
  } else if (type == "path") {
    auto ch = makeNodeFromXML<TypedChannel<PathData*>>(node, doc);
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
      glyph->path->sourceLine = node->line;
      *glyph->path = PathDataFromSVGString(pathAttr);
    }
  }
  auto imageAttr = GetAttribute(node, "image");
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

static StrokeLayerStyle* ParseStrokeLayerStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<StrokeLayerStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects = GetBoolAttribute(
      node, "excludeChildEffects", Default<StrokeLayerStyle>().excludeChildEffects, doc);
  style->color = GetColorAttribute(node, "color", doc);
  style->size = GetFloatAttribute(node, "size", Default<StrokeLayerStyle>().size, doc);
  style->alpha = GetFloatAttribute(node, "alpha", Default<StrokeLayerStyle>().alpha, doc);
  auto position = GetAttribute(node, "position");
  if (position == "inside") {
    style->position = StrokePosition::Inside;
  } else if (position == "center") {
    style->position = StrokePosition::Center;
  }
  return style;
}

static GradientOverlayStyle* ParseGradientOverlayStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<GradientOverlayStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "normal", doc, BlendMode);
  style->excludeChildEffects = GetBoolAttribute(
      node, "excludeChildEffects", Default<GradientOverlayStyle>().excludeChildEffects, doc);
  style->alpha = GetFloatAttribute(node, "alpha", Default<GradientOverlayStyle>().alpha, doc);
  style->angle = GetFloatAttribute(node, "angle", Default<GradientOverlayStyle>().angle, doc);
  auto overlayType = GetAttribute(node, "overlayType");
  if (overlayType == "radial") {
    style->overlayType = GradientOverlayType::Radial;
  } else if (overlayType == "reflected") {
    style->overlayType = GradientOverlayType::Reflected;
  } else if (overlayType == "angle") {
    style->overlayType = GradientOverlayType::Angle;
  }
  style->reverse = GetBoolAttribute(node, "reverse", Default<GradientOverlayStyle>().reverse, doc);
  style->alignWithLayer =
      GetBoolAttribute(node, "alignWithLayer", Default<GradientOverlayStyle>().alignWithLayer, doc);
  style->scale = GetFloatAttribute(node, "scale", Default<GradientOverlayStyle>().scale, doc);
  style->offsetX = GetFloatAttribute(node, "offsetX", 0.0f, doc);
  style->offsetY = GetFloatAttribute(node, "offsetY", 0.0f, doc);
  auto child = node->firstChild;
  while (child) {
    if (child->type == DOMNodeType::Element && child->name != "data") {
      auto* source = ParseColorSource(child.get(), doc);
      if (source != nullptr && source->nodeType() != NodeType::SolidColor &&
          source->nodeType() != NodeType::ImagePattern) {
        style->gradient = static_cast<Gradient*>(source);
        break;
      }
    }
    child = child->nextSibling;
  }
  return style;
}

static OuterGlowStyle* ParseOuterGlowStyle(const DOMNode* node, PAGXDocument* doc) {
  auto style = makeNodeFromXML<OuterGlowStyle>(node, doc);
  if (!style) {
    return nullptr;
  }
  style->blendMode = GET_ENUM(node, "blendMode", "screen", doc, BlendMode);
  style->excludeChildEffects = GetBoolAttribute(node, "excludeChildEffects",
                                                Default<OuterGlowStyle>().excludeChildEffects, doc);
  style->color = GetColorAttribute(node, "color", doc);
  style->size = GetFloatAttribute(node, "size", Default<OuterGlowStyle>().size, doc);
  style->alpha = GetFloatAttribute(node, "alpha", Default<OuterGlowStyle>().alpha, doc);
  style->spread = GetFloatAttribute(node, "spread", Default<OuterGlowStyle>().spread, doc);
  style->range = GetFloatAttribute(node, "range", Default<OuterGlowStyle>().range, doc);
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

static MotionTileFilter* ParseMotionTileFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<MotionTileFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->tileCenter =
      GetPointAttribute(node, "tileCenter", Default<MotionTileFilter>().tileCenter, doc);
  filter->tileWidth =
      GetFloatAttribute(node, "tileWidth", Default<MotionTileFilter>().tileWidth, doc);
  filter->tileHeight =
      GetFloatAttribute(node, "tileHeight", Default<MotionTileFilter>().tileHeight, doc);
  filter->outputWidth =
      GetFloatAttribute(node, "outputWidth", Default<MotionTileFilter>().outputWidth, doc);
  filter->outputHeight =
      GetFloatAttribute(node, "outputHeight", Default<MotionTileFilter>().outputHeight, doc);
  filter->mirrorEdges =
      GetBoolAttribute(node, "mirrorEdges", Default<MotionTileFilter>().mirrorEdges, doc);
  filter->phase = GetFloatAttribute(node, "phase", Default<MotionTileFilter>().phase, doc);
  filter->horizontalPhaseShift = GetBoolAttribute(
      node, "horizontalPhaseShift", Default<MotionTileFilter>().horizontalPhaseShift, doc);
  return filter;
}

static LevelsIndividualFilter* ParseLevelsIndividualFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<LevelsIndividualFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  auto defaults = Default<LevelsIndividualFilter>();
  filter->inputBlack = GetFloatAttribute(node, "inputBlack", defaults.inputBlack, doc);
  filter->inputWhite = GetFloatAttribute(node, "inputWhite", defaults.inputWhite, doc);
  filter->gamma = GetFloatAttribute(node, "gamma", defaults.gamma, doc);
  filter->outputBlack = GetFloatAttribute(node, "outputBlack", defaults.outputBlack, doc);
  filter->outputWhite = GetFloatAttribute(node, "outputWhite", defaults.outputWhite, doc);
  filter->redInputBlack = GetFloatAttribute(node, "redInputBlack", defaults.redInputBlack, doc);
  filter->redInputWhite = GetFloatAttribute(node, "redInputWhite", defaults.redInputWhite, doc);
  filter->redGamma = GetFloatAttribute(node, "redGamma", defaults.redGamma, doc);
  filter->redOutputBlack = GetFloatAttribute(node, "redOutputBlack", defaults.redOutputBlack, doc);
  filter->redOutputWhite = GetFloatAttribute(node, "redOutputWhite", defaults.redOutputWhite, doc);
  filter->greenInputBlack =
      GetFloatAttribute(node, "greenInputBlack", defaults.greenInputBlack, doc);
  filter->greenInputWhite =
      GetFloatAttribute(node, "greenInputWhite", defaults.greenInputWhite, doc);
  filter->greenGamma = GetFloatAttribute(node, "greenGamma", defaults.greenGamma, doc);
  filter->greenOutputBlack =
      GetFloatAttribute(node, "greenOutputBlack", defaults.greenOutputBlack, doc);
  filter->greenOutputWhite =
      GetFloatAttribute(node, "greenOutputWhite", defaults.greenOutputWhite, doc);
  filter->blueInputBlack = GetFloatAttribute(node, "blueInputBlack", defaults.blueInputBlack, doc);
  filter->blueInputWhite = GetFloatAttribute(node, "blueInputWhite", defaults.blueInputWhite, doc);
  filter->blueGamma = GetFloatAttribute(node, "blueGamma", defaults.blueGamma, doc);
  filter->blueOutputBlack =
      GetFloatAttribute(node, "blueOutputBlack", defaults.blueOutputBlack, doc);
  filter->blueOutputWhite =
      GetFloatAttribute(node, "blueOutputWhite", defaults.blueOutputWhite, doc);
  return filter;
}

static CornerPinFilter* ParseCornerPinFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<CornerPinFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->upperLeft =
      GetPointAttribute(node, "upperLeft", Default<CornerPinFilter>().upperLeft, doc);
  filter->upperRight =
      GetPointAttribute(node, "upperRight", Default<CornerPinFilter>().upperRight, doc);
  filter->lowerLeft =
      GetPointAttribute(node, "lowerLeft", Default<CornerPinFilter>().lowerLeft, doc);
  filter->lowerRight =
      GetPointAttribute(node, "lowerRight", Default<CornerPinFilter>().lowerRight, doc);
  return filter;
}

static BulgeFilter* ParseBulgeFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<BulgeFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->horizontalRadius =
      GetFloatAttribute(node, "horizontalRadius", Default<BulgeFilter>().horizontalRadius, doc);
  filter->verticalRadius =
      GetFloatAttribute(node, "verticalRadius", Default<BulgeFilter>().verticalRadius, doc);
  filter->bulgeCenter =
      GetPointAttribute(node, "bulgeCenter", Default<BulgeFilter>().bulgeCenter, doc);
  filter->bulgeHeight =
      GetFloatAttribute(node, "bulgeHeight", Default<BulgeFilter>().bulgeHeight, doc);
  filter->taperRadius =
      GetFloatAttribute(node, "taperRadius", Default<BulgeFilter>().taperRadius, doc);
  filter->pinning = GetBoolAttribute(node, "pinning", Default<BulgeFilter>().pinning, doc);
  return filter;
}

static GlowFilter* ParseGlowFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<GlowFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->glowThreshold =
      GetFloatAttribute(node, "glowThreshold", Default<GlowFilter>().glowThreshold, doc);
  filter->glowRadius = GetFloatAttribute(node, "glowRadius", Default<GlowFilter>().glowRadius, doc);
  filter->glowIntensity =
      GetFloatAttribute(node, "glowIntensity", Default<GlowFilter>().glowIntensity, doc);
  return filter;
}

static DisplacementMapFilter* ParseDisplacementMapFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<DisplacementMapFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->useForHorizontalDisplacement =
      GET_ENUM(node, "useForHorizontalDisplacement", "red", doc, DisplacementMapSource);
  filter->maxHorizontalDisplacement =
      GetFloatAttribute(node, "maxHorizontalDisplacement",
                        Default<DisplacementMapFilter>().maxHorizontalDisplacement, doc);
  filter->useForVerticalDisplacement =
      GET_ENUM(node, "useForVerticalDisplacement", "red", doc, DisplacementMapSource);
  filter->maxVerticalDisplacement =
      GetFloatAttribute(node, "maxVerticalDisplacement",
                        Default<DisplacementMapFilter>().maxVerticalDisplacement, doc);
  filter->displacementMapBehavior =
      GET_ENUM(node, "displacementMapBehavior", "centerMap", doc, DisplacementMapBehavior);
  filter->edgeBehavior =
      GetBoolAttribute(node, "edgeBehavior", Default<DisplacementMapFilter>().edgeBehavior, doc);
  filter->expandOutput =
      GetBoolAttribute(node, "expandOutput", Default<DisplacementMapFilter>().expandOutput, doc);
  auto mapAttr = GetAttribute(node, "map");
  if (!mapAttr.empty() && mapAttr[0] == '@') {
    filter->displacementMapLayer = doc->findNode<Layer>(mapAttr.substr(1));
    if (!filter->displacementMapLayer) {
      gPendingDisplacementMapRefs.push_back({filter, mapAttr.substr(1), node});
    }
  }
  return filter;
}

static RadialBlurFilter* ParseRadialBlurFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<RadialBlurFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->amount = GetFloatAttribute(node, "amount", Default<RadialBlurFilter>().amount, doc);
  filter->center = GetPointAttribute(node, "center", Default<RadialBlurFilter>().center, doc);
  filter->mode = GET_ENUM(node, "mode", "spin", doc, RadialBlurMode);
  filter->antialias = GET_ENUM(node, "antialias", "low", doc, RadialBlurAntialias);
  return filter;
}

static BrightnessContrastFilter* ParseBrightnessContrastFilter(const DOMNode* node,
                                                               PAGXDocument* doc) {
  auto filter = makeNodeFromXML<BrightnessContrastFilter>(node, doc);
  if (filter != nullptr) {
    filter->brightness =
        GetFloatAttribute(node, "brightness", Default<BrightnessContrastFilter>().brightness, doc);
    filter->contrast =
        GetFloatAttribute(node, "contrast", Default<BrightnessContrastFilter>().contrast, doc);
    filter->useOldVersion = GetBoolAttribute(
        node, "useOldVersion", Default<BrightnessContrastFilter>().useOldVersion, doc);
  }
  return filter;
}

static HueSaturationFilter* ParseHueSaturationFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<HueSaturationFilter>(node, doc);
  if (filter != nullptr) {
    filter->hue = GetFloatAttribute(node, "hue", Default<HueSaturationFilter>().hue, doc);
    filter->saturation =
        GetFloatAttribute(node, "saturation", Default<HueSaturationFilter>().saturation, doc);
    filter->lightness =
        GetFloatAttribute(node, "lightness", Default<HueSaturationFilter>().lightness, doc);
    filter->colorize =
        GetBoolAttribute(node, "colorize", Default<HueSaturationFilter>().colorize, doc);
    filter->colorizeHue =
        GetFloatAttribute(node, "colorizeHue", Default<HueSaturationFilter>().colorizeHue, doc);
    filter->colorizeSaturation = GetFloatAttribute(
        node, "colorizeSaturation", Default<HueSaturationFilter>().colorizeSaturation, doc);
    filter->colorizeLightness = GetFloatAttribute(
        node, "colorizeLightness", Default<HueSaturationFilter>().colorizeLightness, doc);
  }
  return filter;
}

static MosaicFilter* ParseMosaicFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<MosaicFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->horizontalBlocks =
      GetFloatAttribute(node, "horizontalBlocks", Default<MosaicFilter>().horizontalBlocks, doc);
  filter->verticalBlocks =
      GetFloatAttribute(node, "verticalBlocks", Default<MosaicFilter>().verticalBlocks, doc);
  filter->sharpColors =
      GetBoolAttribute(node, "sharpColors", Default<MosaicFilter>().sharpColors, doc);
  return filter;
}

static NoiseFilter* ParseNoiseFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<NoiseFilter>(node, doc);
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

static BlurFilter* ParseBlurFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<BlurFilter>(node, doc);
  if (!filter) {
    return nullptr;
  }
  filter->blurX = GetFloatAttribute(node, "blurX", Default<BlurFilter>().blurX, doc);
  filter->blurY = GetFloatAttribute(node, "blurY", Default<BlurFilter>().blurY, doc);
  filter->tileMode = GET_ENUM(node, "tileMode", "decal", doc, TileMode);
  return filter;
}

static DropShadowFilter* ParseDropShadowFilter(const DOMNode* node, PAGXDocument* doc) {
  auto filter = makeNodeFromXML<DropShadowFilter>(node, doc);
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
  auto filter = makeNodeFromXML<InnerShadowFilter>(node, doc);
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
  auto filter = makeNodeFromXML<BlendFilter>(node, doc);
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
  auto filter = makeNodeFromXML<ColorMatrixFilter>(node, doc);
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
  long value = strtol(str->c_str(), &endPtr, 10);
  if (endPtr == str->c_str()) {
    if (doc) {
      ReportError(doc, node, "Invalid value '" + *str + "' for '" + name + "' attribute.");
    }
    return defaultValue;
  }
  if (value < INT_MIN || value > INT_MAX) {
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

static const char* SkipWhitespaceAndComma(const char* ptr, const char* end) {
  while (ptr < end && (*ptr == ' ' || *ptr == '\t' || *ptr == ',')) {
    ++ptr;
  }
  return ptr;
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

namespace {
int parseHexDigit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}
}  // namespace

static Color ParseColor(const std::string& str, bool* outValid) {
  if (str.empty()) {
    if (outValid) {
      *outValid = false;
    }
    return {};
  }
  // Hex format: #RGB, #RRGGBB, #RRGGBBAA (sRGB)
  if (str[0] == '#') {
    Color color = {};
    color.colorSpace = ColorSpace::SRGB;
    if (str.size() == 4) {
      int r = parseHexDigit(str[1]);
      int g = parseHexDigit(str[2]);
      int b = parseHexDigit(str[3]);
      if (r < 0 || g < 0 || b < 0) {
        if (outValid) {
          *outValid = false;
        }
        return {};
      }
      color.red = static_cast<float>(r * 17) / 255.0f;
      color.green = static_cast<float>(g * 17) / 255.0f;
      color.blue = static_cast<float>(b * 17) / 255.0f;
      color.alpha = 1.0f;
      if (outValid) {
        *outValid = true;
      }
      return color;
    }
    if (str.size() == 7 || str.size() == 9) {
      int r1 = parseHexDigit(str[1]);
      int r2 = parseHexDigit(str[2]);
      int g1 = parseHexDigit(str[3]);
      int g2 = parseHexDigit(str[4]);
      int b1 = parseHexDigit(str[5]);
      int b2 = parseHexDigit(str[6]);
      if (r1 < 0 || r2 < 0 || g1 < 0 || g2 < 0 || b1 < 0 || b2 < 0) {
        if (outValid) {
          *outValid = false;
        }
        return {};
      }
      int r = r1 * 16 + r2;
      int g = g1 * 16 + g2;
      int b = b1 * 16 + b2;
      color.red = static_cast<float>(r) / 255.0f;
      color.green = static_cast<float>(g) / 255.0f;
      color.blue = static_cast<float>(b) / 255.0f;
      if (str.size() == 9) {
        int a1 = parseHexDigit(str[7]);
        int a2 = parseHexDigit(str[8]);
        if (a1 < 0 || a2 < 0) {
          if (outValid) {
            *outValid = false;
          }
          return {};
        }
        color.alpha = static_cast<float>(a1 * 16 + a2) / 255.0f;
      } else {
        color.alpha = 1.0f;
      }
      if (outValid) {
        *outValid = true;
      }
      return color;
    }
  }
  // sRGB float format: srgb(r, g, b) or srgb(r, g, b, a)
  // Display P3 format: p3(r, g, b) or p3(r, g, b, a)
  struct FunctionalColorFormat {
    const char* prefix;
    size_t prefixLen;
    ColorSpace colorSpace;
  };
  static const FunctionalColorFormat formats[] = {
      {"srgb(", 5, ColorSpace::SRGB},
      {"p3(", 3, ColorSpace::DisplayP3},
  };
  for (const auto& fmt : formats) {
    if (str.compare(0, fmt.prefixLen, fmt.prefix) != 0) {
      continue;
    }
    const char* ptr = str.c_str() + fmt.prefixLen;
    const char* strEnd = str.c_str() + str.size();
    char* endPtr = nullptr;
    float components[4] = {};
    int count = 0;
    for (; count < 4 && ptr < strEnd && *ptr != ')'; ++count) {
      ptr = SkipWhitespaceAndComma(ptr, strEnd);
      if (ptr >= strEnd || *ptr == ')') {
        break;
      }
      components[count] = strtof(ptr, &endPtr);
      if (endPtr == ptr) {
        break;
      }
      ptr = endPtr;
    }
    if (count < 3) {
      continue;
    }
    Color color = {};
    color.red = components[0];
    color.green = components[1];
    color.blue = components[2];
    color.alpha = count >= 4 ? components[3] : 1.0f;
    color.colorSpace = fmt.colorSpace;
    if (outValid) {
      *outValid = true;
    }
    return color;
  }
  if (outValid) {
    *outValid = false;
  }
  return {};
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

static void ResolveRelativePath(const std::string& basePath, std::string& path) {
  if (path.empty() || path[0] == '/' || path.find("://") != std::string::npos) {
    return;
  }
  path = basePath + path;
}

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
          ResolveRelativePath(basePath, image->filePath);
        }
        if (node->nodeType() == NodeType::Font) {
          auto* font = static_cast<Font*>(node.get());
          ResolveRelativePath(basePath, font->file);
        }
      }
    }
  }
  return doc;
}

std::shared_ptr<PAGXDocument> PAGXImporter::FromXML(const std::string& xmlContent) {
  return FromXML(reinterpret_cast<const uint8_t*>(xmlContent.data()), xmlContent.size());
}

std::shared_ptr<PAGXDocument> PAGXImporter::FromXML(const uint8_t* data, size_t length) {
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
  return doc;
}

static void ParseDocument(const DOMNode* root, PAGXDocument* doc) {
  doc->width = GetFloatAttribute(root, "width", 0, doc);
  doc->height = GetFloatAttribute(root, "height", 0, doc);
  ParseCustomData(root, doc);
  gPendingMaskRefs.clear();
  gPendingDisplacementMapRefs.clear();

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

  // Displacement map layers resolve with the same forward-reference pass.
  for (const auto& pending : gPendingDisplacementMapRefs) {
    auto* mapLayer = doc->findNode<Layer>(pending.mapId);
    if (mapLayer) {
      pending.owner->displacementMapLayer = mapLayer;
    } else {
      ReportError(doc, pending.node,
                  "Resource '@" + pending.mapId + "' not found for 'map' attribute.");
    }
  }
  gPendingDisplacementMapRefs.clear();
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
