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

#include <cstddef>
#include <string>
#include <vector>
#include "pagx/types/LayerPlacement.h"
#include "pagx/types/MaskType.h"
#include "pagx/utils/CSSFontStyle.h"

namespace pagx {

class Composition;
class Element;
class Fill;
class Layer;
class LayerFilter;
class LayerStyle;
class Node;
class PAGXDocument;
class Path;
class Repeater;
class Stroke;
class Text;

/** Identity of one actual layer slot in the mounted document instance graph. */
struct SVGDocumentLayerContext {
  const Layer* source = nullptr;
  std::string instancePath = {};
  std::string layerPath = {};
  bool isBindingTarget = true;
};

/** One copy segment formatted as `/from<path>/copy[index]` or `/repeat<path>/copy[index]`. */
struct SVGDocumentProvenanceCopyRef {
  std::string path = {};
  size_t copyIndex = 0;
};

/** One source provenance segment: `/origin<path>` followed by its own copy segments. */
struct SVGDocumentProvenanceOriginRef {
  std::string path = {};
  std::vector<SVGDocumentProvenanceCopyRef> copies = {};
};

/** Stable identity segments of one authored draw after element paths are resolved. */
struct SVGDocumentDrawIdentityParts {
  std::string layerPath = {};
  std::string sourcePath = {};
  std::string painterPath = {};
  std::vector<SVGDocumentProvenanceOriginRef> origins = {};
  std::vector<SVGDocumentProvenanceCopyRef> repeats = {};
  size_t glyphOrdinal = 0;
  bool overlay = false;
};

/** Formats one authored draw identity from already resolved provenance path segments. */
std::string FormatSVGDocumentDrawIdentity(const SVGDocumentDrawIdentityParts& parts);

/** True when `value` is a legal XML Name that can be emitted as an SVG id. */
bool IsValidSVGId(const std::string& value);

/** Maps an authored id to a legal XML Name; legal names pass through unchanged. */
std::string NormalizeSVGId(const std::string& value);

/** Real face weight and slant parsed from a PAGX `fontStyle` label. */
struct CSSFontFaceStyle {
  int weight = 400;
  bool italic = false;
};

/** Parses a PAGX `fontStyle` label into the real face weight and slant used by CSS output. */
inline CSSFontFaceStyle ParseCSSFontFaceStyle(const std::string& fontStyle) {
  const auto parsed = ParseFontStyleName(fontStyle);
  CSSFontFaceStyle face = {};
  face.weight = parsed.weight;
  face.italic = parsed.italic;
  return face;
}

/** Formats a real face weight as CSS; 400 is empty because CSS defaults to regular. */
inline std::string FormatCSSFontWeight(int weight) {
  if (weight == 400) {
    return {};
  }
  if (weight == 700) {
    return "bold";
  }
  return std::to_string(weight);
}

/** Formats a real face slant as CSS; upright is empty because CSS defaults to normal. */
inline std::string FormatCSSFontStyle(bool italic) {
  return italic ? std::string("italic") : std::string();
}

// Document-level static authoring model. Every reference names an authored PAGX node, a document
// instance path, an element slot or a Repeater copy identity; runtime draw objects, TGFX painters
// and renderer snapshots never enter this model.

/** Identity of one expanded Repeater copy inside its authored Repeater. */
struct SVGDocumentRepeaterCopy {
  const Repeater* repeater = nullptr;
  size_t copyIndex = 0;

  bool operator==(const SVGDocumentRepeaterCopy& other) const {
    return repeater == other.repeater && copyIndex == other.copyIndex;
  }
};

/** One resolved geometry or group element slot in an authored element list. */
struct SVGDocumentElementRef {
  // Resolved node consumed by the drawer. Modifier baking may make this a resolver-owned clone.
  const Element* element = nullptr;
  // Single authored contributor, or null when a MergePath / Repeater combines several sources.
  const Element* source = nullptr;
  // Every authored contributor, including merged and repeated geometry in source order.
  std::vector<const Element*> sources = {};
  // Non-null when the resolved slot is path geometry, whether authored or baked by a modifier.
  const Path* path = nullptr;
  // Enclosing Repeater copies, outermost first.
  std::vector<SVGDocumentRepeaterCopy> copies = {};
};

/** One authored Text slot, including a resolver-owned clone after TextModifier / TextPath baking. */
struct SVGDocumentTextRef {
  const Text* text = nullptr;
  const Element* source = nullptr;
  std::vector<const Element*> sources = {};
  std::vector<SVGDocumentRepeaterCopy> copies = {};
};

/**
 * One Fill or Stroke capture in authoring order. Geometry values are intentionally absent: a
 * painter captures the geometry slots that exist when it is applied, while later modifiers still
 * transform those slots at draw time.
 */
struct SVGDocumentPainterRef {
  const Element* owner = nullptr;
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
  LayerPlacement placement = LayerPlacement::Background;
  const Element* scope = nullptr;
  std::vector<SVGDocumentRepeaterCopy> copies = {};
};

/** Effect nodes authored on one layer instance, in declaration order. */
struct SVGDocumentEffectList {
  std::vector<const LayerFilter*> filters = {};
  std::vector<const LayerStyle*> styles = {};

  bool empty() const {
    return filters.empty() && styles.empty();
  }
};

/** One layer instance in the document instance graph. */
struct SVGDocumentLayerNode {
  const Layer* source = nullptr;
  std::string instancePath = "root";
  std::string layerPath = {};
  const Layer* parentSource = nullptr;
  std::string parentLayerPath = {};
  // Set when this layer is mounted through a Composition slot.
  const Composition* compositionSource = nullptr;
  std::string compositionInstancePath = {};
  // Mask link authored on the owner; a shared mask layer is referenced by several owners.
  const Layer* maskSource = nullptr;
  std::string maskLayerPath = {};
  MaskType maskType = MaskType::Alpha;
  bool maskVisible = false;
  std::vector<const Element*> contents = {};
  std::vector<SVGDocumentElementRef> elements = {};
  std::vector<SVGDocumentTextRef> texts = {};
  std::vector<SVGDocumentPainterRef> backgroundPainters = {};
  std::vector<SVGDocumentPainterRef> foregroundPainters = {};
  SVGDocumentEffectList effects = {};
  std::vector<SVGDocumentLayerNode> children = {};
  std::vector<SVGDocumentLayerNode> compositionLayers = {};
};

/** Root of one static document scene plan. */
struct SVGDocumentScene {
  const PAGXDocument* document = nullptr;
  std::string rootInstancePath = "root";
  std::vector<SVGDocumentLayerNode> layers = {};
};

}  // namespace pagx
