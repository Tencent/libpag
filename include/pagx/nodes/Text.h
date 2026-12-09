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

#include <string>
#include <vector>
#include "pagx/nodes/Element.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/types/Point.h"
#include "pagx/types/TextAnchor.h"
#include "pagx/types/TextBaseline.h"

namespace pagx {

/**
 * Text is a geometry element that produces a glyph list after text shaping, which accumulates into
 * the rendering context for subsequent modifiers or painters. It supports two rendering modes:
 * - Pre-shaped mode: Uses GlyphRun children with precomputed glyph IDs and positions, rendered
 *   with embedded fonts to ensure cross-platform consistency.
 * - Runtime shaping mode: Performs text shaping at runtime using the text content and font
 *   properties. Results may vary slightly across platforms due to font and shaping differences.
 */
class Text : public Element, public LayoutNode {
 public:
  /**
   * The text content to render. Supports newline characters (\n) for line breaks, which use the
   * font metrics line height (ascent + descent + leading).
   */
  std::string text = {};

  /**
   * The position of the text origin (x, y where y is the baseline). The default value is (0, 0).
   */
  Point position = {};

  /**
   * The font family name (e.g., "Arial", "Helvetica"). Used for runtime shaping.
   */
  std::string fontFamily = {};

  /**
   * The font style/variant name (e.g., "Regular", "Bold", "Italic", "Bold Italic"). This
   * corresponds to the specific font file variant. The default value is an empty string, which
   * typically resolves to "Regular" during font matching.
   */
  std::string fontStyle = {};

  /**
   * The font size in pixels. The default value is 12.
   */
  float fontSize = 12.0f;

  /**
   * The letter spacing (tracking) value that adjusts spacing between characters. The default value
   * is 0.
   */
  float letterSpacing = 0.0f;

  /**
   * Whether to apply algorithmic bolding. The default value is false.
   */
  bool fauxBold = false;

  /**
   * Whether to apply algorithmic slanting. The default value is false.
   */
  bool fauxItalic = false;

  /**
   * The text anchor alignment. Controls how text is positioned relative to its origin. Start means
   * the origin is at the text start, Center centers the text on the origin, and End places the text
   * ending at the origin. Ignored when a TextBox controls the layout. The default value is Start.
   */
  TextAnchor textAnchor = TextAnchor::Start;

  /**
   * Pre-shaped glyph runs. When present, these are used for rendering instead of runtime shaping.
   */
  std::vector<GlyphRun*> glyphRuns = {};

  /**
   * Specifies how position.y is interpreted. LineBox (default): position.y is the top of the
   * linebox (based on font metrics line height). Alphabetic: position.y is the alphabetic baseline.
   */
  TextBaseline baseline = TextBaseline::LineBox;

  ~Text() override;

  /** Returns the text position adjusted to the layout bounds. */
  Point renderPosition() const;

  /** Returns the effective font size after layout scaling. */
  float renderFontSize() const;

  NodeType nodeType() const override {
    return NodeType::Text;
  }

 protected:
  void onMeasure(LayoutContext* context) override;
  void setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) override;

 public:
  struct GlyphData;

  /**
   * Text products owned by one consumer. A consumer such as the export session installs a block
   * before running layout so the authored node keeps its own shaped output; clearing it restores
   * the document's values.
   */
  struct TextOutputs {
    GlyphData* glyphData = nullptr;
    Rect textBounds = {};
    float textScale = 1.0f;
  };

  /** Installs or clears the per-consumer text output block. The block is borrowed. */
  void setTextOutputs(TextOutputs* outputs) {
    if (outputs != nullptr && _textOutputs == nullptr) {
      outputs->textBounds = _textBounds;
      outputs->textScale = _textScale;
    }
    _textOutputs = outputs;
  }

 private:
  Text();

  GlyphData*& glyphData() {
    return _textOutputs != nullptr ? _textOutputs->glyphData : _glyphData;
  }
  GlyphData* glyphData() const {
    return _textOutputs != nullptr ? _textOutputs->glyphData : _glyphData;
  }
  Rect& textBounds() {
    return _textOutputs != nullptr ? _textOutputs->textBounds : _textBounds;
  }
  const Rect& textBounds() const {
    return _textOutputs != nullptr ? _textOutputs->textBounds : _textBounds;
  }
  float& textScale() {
    return _textOutputs != nullptr ? _textOutputs->textScale : _textScale;
  }
  float textScale() const {
    return _textOutputs != nullptr ? _textOutputs->textScale : _textScale;
  }

  GlyphData* _glyphData;
  Rect _textBounds = {};
  float _textScale = 1.0f;
  TextOutputs* _textOutputs = nullptr;

  friend class FontEmbedder;
  friend class GlyphRunRenderer;
  friend class HTMLWriter;
  friend class LayerBuilderContext;
  friend class PAGXDocument;
  friend class TextBox;
  friend class TextLayout;
  friend class ModifierResolver;
};

}  // namespace pagx
