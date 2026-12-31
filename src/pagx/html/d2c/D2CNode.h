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

#include <map>
#include <optional>
#include <string>
#include <vector>
#include "pagx/HTMLD2CPage.h"
#include "pagx/nodes/Layer.h"
#include "pagx/types/ScaleMode.h"

namespace pagx {
class Image;
namespace d2c {

using Style = std::map<std::string, std::string>;
enum class Kind { Box, Text, Input, Shape, Placeholder, Slot };
enum class Sizing { Fixed, Hug, Fill };
enum class InkSpan { None, Width, Height };

struct Layout {
  bool row = false;
  bool reverse = false;
  // A single grid column preserves the original paint order of out-of-order visual rows.
  std::vector<float> gridRows = {};
  // Minimum advances of editable items in an out-of-order horizontal strip.
  std::vector<float> gridColumns = {};
  std::optional<float> gridRightInset = {};
  float gap = 0;
  float rowGap = 0;
  Padding padding = {};
  bool wrap = false;
  Alignment align = Alignment::Start;
  Arrangement justify = Arrangement::Start;
};

struct TextRun {
  std::string text = {};
  std::string family = {};
  int weight = 400;
  float size = 12;
  float spacing = 0;
  std::string color = "#000000";
  std::string colorProperty = "color";
  Style decoration = {};
};

struct SvgContent {
  Rect bounds = {};
  std::string body = {};
};

struct D2CNode {
  Kind kind = Kind::Box;
  std::string name = {};
  const Layer* source = nullptr;
  const Node* sourceParent = nullptr;
  const Layer* componentSource = nullptr;
  std::vector<const Layer*> instances = {};
  std::string sourceId = {};
  std::string component = {};
  std::string componentName = {};
  std::optional<Point> pageOffset = {};
  Rect box = {};
  // Local ink can extend beyond the layout slot. A full-length rule follows one
  // dimension of the slot as it grows, without stretching the stroke thickness.
  std::optional<Rect> inkBounds = {};
  InkSpan inkSpan = InkSpan::None;
  std::optional<Rect> transformedBounds = {};
  Sizing widthType = Sizing::Fixed;
  Sizing heightType = Sizing::Fixed;
  bool flow = false;
  float grow = 0;
  bool nativeSizing = false;
  bool stretch = false;
  bool flowText = false;
  bool fits = true;
  bool inferred = false;
  bool stacked = false;
  bool backgroundLayer = false;
  bool partialLayerPaint = false;  // A paint phase of a layer that also owns other content.
  bool staticAnchor = false;
  bool passThrough = false;
  bool boundedColumn = false;
  std::optional<float> paddingTop = {};
  float paddingBottom = 0;
  float marginLeft = 0;
  float marginTop = 0;
  size_t gridRow = 0;
  size_t gridColumn = 0;
  std::optional<Alignment> alignSelf = {};
  size_t z = 0;
  bool clip = false;
  float opacity = 1;
  std::string blend = {};
  std::string transform = {};
  Style paint = {};
  std::optional<Layout> layout = {};
  std::vector<D2CNode> children = {};
  std::vector<TextRun> runs = {};
  size_t baseRun = 0;
  Style textStyle = {};
  std::optional<float> fixedWidth = {};
  std::optional<float> fixedHeight = {};
  bool wrap = false;
  bool multiline = false;
  bool newline = false;
  int maxLines = 0;  // Effective line limit. Zero means truncation is disabled.
  bool centeredText = false;
  bool email = false;
  bool largeImage = false;
  const Image* image = nullptr;
  bool useImageAsset = false;
  // Preserve the paint view even when buildPaintPhase reassigns source to the original layer.
  const Layer* paintLayer = nullptr;
  Rect assetBounds = {};
  const HTMLD2CPage::Raster* raster = nullptr;
  ScaleMode scaleMode = ScaleMode::Zoom;
  std::optional<SvgContent> svg = {};
  std::string tag = {};
  std::string role = {};
  std::string hint = {};
  bool semanticContext = false;

  bool canExport() const {
    return kind == Kind::Placeholder && !svg && !partialLayerPaint && !sourceId.empty();
  }

  std::string plainText() const {
    std::string result;
    for (const auto& run : runs) result += run.text;
    return result;
  }
};

struct Frame {
  const Layer* layer = nullptr;  // null represents the entire document canvas
  std::string name = {};
  Rect bounds = {};
  size_t index = 0;
};

inline float Right(const Rect& r) {
  return r.x + r.width;
}
inline float Bottom(const Rect& r) {
  return r.y + r.height;
}
inline bool Contains(const Rect& outer, const Rect& inner, float tolerance = 0) {
  return inner.x >= outer.x - tolerance && inner.y >= outer.y - tolerance &&
         Right(inner) <= Right(outer) + tolerance && Bottom(inner) <= Bottom(outer) + tolerance;
}

}  // namespace d2c
}  // namespace pagx
