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
#include <set>
#include "pagx/html/HTMLPage.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CConverter.h"

namespace pagx {
class HTMLStructure {
 public:
  static bool Enabled(const HTMLExportRequest& options);
  HTMLStructure(PAGXDocument& document, const d2c::Frame& frame, const HTMLExportRequest& options,
                d2c::Converter* converter, HTMLWriterContext& context);
  const std::map<uint32_t, uint16_t>* aliases(const Font* font) const;
  bool grows(const Layer* layer) const;
  const char* tag(const Layer* layer) const;
  bool omitted(const Layer* layer) const;
  void host(HTMLBuilder& out, const Layer* layer, std::string& style, float alpha);
  bool writeLeaf(HTMLBuilder& out, const Layer* layer, float alpha);
  std::string component(const Layer* layer) const;
  void beginChild(HTMLBuilder& out, const Layer* parent, size_t index) const;
  void endChild(HTMLBuilder& out, const Layer* parent, size_t index) const;
  void recordComponent(const std::string& id, const HTMLBuilder& out, size_t start);
  std::string finish();
  std::map<std::string, std::set<int>> fontWeights;

 private:
  struct GlyphPosition {
    uint32_t character;
    uint16_t glyph;
    float x, y;
    std::string value;
  };
  struct Paragraph {
    const Text* text = nullptr;
    const Fill* fill = nullptr;
    const TextBox* box = nullptr;
    const Font* font = nullptr;
    std::vector<GlyphPosition> glyphs;
    float lineHeight = 0;
    bool flexible = false;
    bool ownsTextBox = false;
  };
  const HTMLExportRequest& options;
  HTMLWriterContext& ctx;
  std::map<const Layer*, Paragraph> paragraphs;
  std::map<const Font*, std::map<uint32_t, uint16_t>> fonts;
  std::map<const Layer*, std::string> roles;
  std::map<const Layer*, std::string> growth;
  std::map<const Layer*, std::string> inferred;
  struct FlexRun {
    size_t first, last;
    std::string style;
  };
  std::map<const Layer*, std::vector<FlexRun>> runs;
  std::map<const Layer*, std::string> margins;
  std::map<const Layer*, std::string> slots;
  std::map<const Layer*, std::string> slotImages;
  std::set<const Layer*> emailFields;
  std::set<const Layer*> textLayers;
  std::set<const Layer*> covered;
  std::set<const Layer*> excludedFromFlow;
  std::map<std::string, std::pair<size_t, std::string>> components;
  bool paragraph(const Layer* layer);
  void infer(const Layer* layer, const std::vector<Layer*>& children);
  bool collectGrowth(const Layer* layer);
  bool editable(const Layer* layer) const;
  const char* textTag(const Layer* layer) const;
  void openTextBox(HTMLBuilder& out, const Layer* layer, const Paragraph& p, float alpha);
  void styleParagraph(HTMLBuilder& out, const Layer* layer, std::string& style, float alpha);
  void diagnostic(const Layer* layer, const std::string& message) const;
};
}  // namespace pagx
