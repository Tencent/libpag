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

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CColorBinding.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"

namespace pagx::d2c {
namespace {
struct TextInput {
  const Text* text;
  TextRun run = {};
};

struct TextPaint {
  const Element* element;
  float alpha;
  bool strokeOverlay = false;
};

// A positive max-lines alone is common in older files, even for unbounded paragraphs.
int LineLimit(const TextBox* box, const Layer* layer, HTMLD2CFrameReport& report) {
  if (!box) return 0;
  const auto& mode = Metadata(box, "text-truncation");
  if (mode.empty() || mode == "0" || mode == "none" || mode == "disabled") return 0;
  if (mode != "1" && mode != "ending") {
    report.diagnostics.push_back("unknown data-text-truncation on " + layer->id);
    return 0;
  }
  auto it = box->customData.find("max-lines");
  if (it == box->customData.end()) {
    // Ardot fixed-size paragraphs truncate at the last full line. A positive TextBox lineHeight
    // fixes the height of every line. Never infer the editable limit from the current glyphs.
    if (Metadata(layer, "text-auto-resize") == "none" && box->overflow == Overflow::Hidden &&
        box->writingMode == WritingMode::Horizontal && box->paragraphAlign == ParagraphAlign::Near &&
        box->wordWrap && box->padding.isZero() && box->height > 0 && box->lineHeight > 0) {
      auto lines = std::floor(static_cast<double>(box->height) / box->lineHeight);
      if (lines > 1 && lines <= std::numeric_limits<int>::max()) return static_cast<int>(lines);
    }
    return 1;
  }
  const auto& value = it->second;
  int lines = 0;
  auto end = value.data() + value.size();
  auto result = std::from_chars(value.data(), end, lines);
  if (result.ec == std::errc{} && result.ptr == end && lines > 0) return lines;
  report.diagnostics.push_back("invalid data-max-lines on " + layer->id);
  return 0;
}

void ApplyTextMetadata(const Text* text, TextRun& run, const std::string& id,
                       HTMLD2CFrameReport& report) {
  const auto& tc = Metadata(text, "text-case");
  if (tc == "1" || tc == "upper") run.decoration["text-transform"] = "uppercase";
  else if (tc == "2" || tc == "lower")
    run.decoration["text-transform"] = "lowercase";
  else if (tc == "3" || tc == "title")
    run.decoration["text-transform"] = "capitalize";
  else if (tc == "4" || tc == "small-caps")
    run.decoration["font-variant"] = "small-caps";
  else if (tc == "5" || tc == "small-caps-forced")
    run.decoration["font-variant"] = "all-small-caps";
  else if (!tc.empty() && tc != "0" && tc != "original")
    report.diagnostics.push_back("unknown data-text-case on " + id);
  const auto& deco = Metadata(text, "text-decoration");
  if (deco == "1" || deco == "underline") run.decoration["text-decoration"] = "underline";
  else if (deco == "2" || deco == "strikethrough")
    run.decoration["text-decoration"] = "line-through";
  else if (!deco.empty() && deco != "0" && deco != "none")
    report.diagnostics.push_back("unknown data-text-decoration on " + id);
}

// Paints are collected back-to-front in the renderer. Walking the elements in reverse gives
// CSS background order and lets us stop at a known opaque fill without copying entire stacks.
void ApplyPaints(const std::vector<TextPaint>& paints, TextInput& input, const Rect& box,
                 const std::string& id, HTMLD2CFrameReport& report) {
  auto& run = input.run;
  std::string background, blends;
  bool opaque = false, hasFill = false, hasBlend = false;
  for (auto phase : {LayerPlacement::Foreground, LayerPlacement::Background}) {
    for (const auto& paint : paints) {
      if (paint.element->nodeType() == NodeType::Stroke) {
        if (paint.strokeOverlay && Metadata(input.text, "emoji") == "true") continue;
        auto* stroke = static_cast<const Stroke*>(paint.element);
        if (stroke->placement != phase || stroke->width <= 0 || paint.alpha <= 0) continue;
        auto color = FirstColor(stroke, stroke->color, paint.alpha);
        if (color.empty()) continue;
        if (run.decoration.count("-webkit-text-stroke")) {
          report.diagnostics.push_back("multiple text strokes, using the top stroke: " + id);
          continue;
        }
        run.decoration["-webkit-text-stroke"] = Pixels(stroke->width) + " " + color;
        if (!background.empty()) run.decoration["paint-order"] = "stroke fill";
        continue;
      }
      auto* fill = static_cast<const Fill*>(paint.element);
      if (fill->placement != phase || opaque) continue;
      hasFill = true;
      if (paint.alpha <= 0) continue;
      auto value = PaintValue(fill, fill->color, paint.alpha, box, &report);
      if (value.empty()) {
        if (fill->color && fill->color->nodeType() != NodeType::SolidColor)
          report.diagnostics.push_back("unsupported editable text fill: " + id);
        continue;
      }
      auto binding = ColorBinding::Read(fill, fill->color);
      bool gradient = value.find("gradient(") != std::string::npos;
      if (background.empty() && !gradient) {
        if (binding)
          std::tie(run.colorProperty, run.color) = binding.cssProperty("color", paint.alpha);
        else
          run.color = value;
      } else {
        run.decoration["background-clip"] = "text";
        run.decoration["-webkit-background-clip"] = "text";
      }
      if (!background.empty()) {
        background += ", ";
        blends += ", ";
      }
      auto* blend = BlendModeToMixBlendMode(fill->blendMode);
      hasBlend |= fill->blendMode != BlendMode::Normal;
      blends += blend ? blend : "normal";
      background += gradient ? value : "linear-gradient(" + value + ", " + value + ")";
      opaque = !binding && paint.alpha == 1 && fill->blendMode == BlendMode::Normal &&
               fill->color && fill->color->nodeType() == NodeType::SolidColor &&
               static_cast<const SolidColor*>(fill->color)->color.alpha == 1;
    }
  }
  if (run.decoration.count("background-clip")) {
    run.colorProperty = "color";
    run.color = "transparent";
    run.decoration["background"] = std::move(background);
    if (hasBlend) run.decoration["background-blend-mode"] = std::move(blends);
  } else if (hasFill && background.empty()) {
    run.color = "transparent";
  }
  if (hasBlend && !opaque) report.diagnostics.push_back("text blend depends on backdrop: " + id);
}

// A painter captures preceding geometries in its own group. Its alpha is multiplied by the
// groups containing the painter, never by groups enclosing only the captured geometry.
void Collect(const std::vector<Element*>& elements, float alpha, std::vector<TextPaint>& paints,
             std::vector<TextInput>& out, const Rect& box, const std::string& id,
             HTMLD2CFrameReport& report) {
  const auto start = paints.size();
  for (auto it = elements.rbegin(); it != elements.rend(); ++it) {
    auto* e = *it;
    if (e->nodeType() == NodeType::Text) {
      out.push_back({static_cast<const Text*>(e)});
      ApplyPaints(paints, out.back(), box, id, report);
    } else if (e->nodeType() == NodeType::Fill) {
      paints.push_back({e, alpha * static_cast<const Fill*>(e)->alpha});
    } else if (e->nodeType() == NodeType::Stroke) {
      paints.push_back({e, alpha * static_cast<const Stroke*>(e)->alpha});
    } else if (e->nodeType() == NodeType::Group || e->nodeType() == NodeType::TextBox) {
      auto* group = static_cast<const Group*>(e);
      if (Metadata(group, "text-stroke-overlay") == "true") {
        // Ardot duplicates the glyphs solely for the final stroke pass. Keep its painters in
        // scope for the original spans and never emit a second copy of the editable text.
        for (auto p = group->elements.rbegin(); p != group->elements.rend(); ++p)
          if ((*p)->nodeType() == NodeType::Stroke)
            paints.push_back({*p, alpha * group->alpha * static_cast<const Stroke*>(*p)->alpha, true});
      } else {
        Collect(group->elements, alpha * group->alpha, paints, out, box, id, report);
      }
    }
  }
  paints.resize(start);
}

size_t Codepoints(const std::string& value) {
  return std::count_if(value.begin(), value.end(),
                       [](unsigned char c) { return (c & 0xC0) != 0x80; });
}
bool RestoreLines(const std::vector<TextInput>& texts, std::vector<TextRun>& runs) {
  struct Break {
    size_t run;
    size_t byte;
  };
  std::vector<Break> breaks;
  std::optional<float> prev;
  for (size_t i = 0; i < texts.size(); ++i) {
    const auto& value = runs[i].text;
    std::vector<size_t> boundaries;
    for (size_t j = 0; j < value.size(); ++j)
      if ((static_cast<unsigned char>(value[j]) & 0xc0) != 0x80) boundaries.push_back(j);
    size_t glyph = 0;
    for (auto* g : texts[i].text->glyphRuns) {
      if (g->glyphs.empty()) continue;
      if (glyph >= boundaries.size()) return false;
      if (prev && g->y > *prev + 0.5f) breaks.push_back({i, boundaries[glyph]});
      prev = g->y;
      glyph += g->glyphs.size();
    }
    if (glyph != boundaries.size()) return false;
  }
  for (auto it = breaks.rbegin(); it != breaks.rend(); ++it) {
    auto& value = runs[it->run].text;
    auto index = it->byte;
    auto* previous = &value;
    if (!index && it->run > 0) {
      previous = &runs[it->run - 1].text;
      index = previous->size();
    }
    if (index && ((*previous)[index - 1] == ' ' || (*previous)[index - 1] == '\t'))
      (*previous)[index - 1] = '\n';
    else if (index >= 2 && previous->compare(index - 2, 2, "\xC2\xA0") == 0)
      previous->replace(index - 2, 2, "\n");
    else
      value.insert(it->byte, "\n");
  }
  return !breaks.empty();
}
}  // namespace

bool Converter::textNode(D2CNode& n, const Layer* l, float parentWidth) {
  // The text background is painted before positioning in its parent.
  auto paintBox = localBounds(l);
  auto paintSize = [](float local, float measured) {
    if (local > 0 && std::isfinite(local)) return local;
    return measured > 0 && std::isfinite(measured) ? measured : 1.f;
  };
  paintBox.width = paintSize(paintBox.width, n.box.width);
  paintBox.height = paintSize(paintBox.height, n.box.height);
  std::vector<TextInput> texts;
  std::vector<TextPaint> paints;
  Collect(l->contents, 1, paints, texts, paintBox, l->id, *diagnostics);
  std::reverse(texts.begin(), texts.end());
  auto* tb = First<TextBox>(l->contents, NodeType::TextBox);
  if (texts.empty()) {
    if (!tb && Metadata(l, "node-type") != "13") return false;
    n.runs.emplace_back();
  }
  n.maxLines = LineLimit(tb, l, *diagnostics);
  std::set<std::string> baselines;
  for (auto& [t, r] : texts) {
    r.text = t->text;
    r.family = t->fontFamily;
    r.size = t->fontSize;
    r.spacing = t->letterSpacing;
    auto props = ParseFontStyleToCSS(t->fontStyle);
    r.weight = t->fauxBold ? std::max(700, props.weight) : props.weight;
    if (props.italic || t->fauxItalic) r.decoration["font-style"] = "italic";
    else if (props.oblique)
      r.decoration["font-style"] = "oblique";
    ApplyTextMetadata(t, r, l->id, *diagnostics);
    for (auto* g : t->glyphRuns) baselines.insert(Number(g->y, 1));
    n.runs.push_back(std::move(r));
  }
  n.newline = std::any_of(n.runs.begin(), n.runs.end(),
                          [](const auto& run) { return run.text.find('\n') != std::string::npos; });
  n.multiline = baselines.size() > 1 || n.newline;
  const auto& resize = Metadata(l, "text-auto-resize");
  if (!n.maxLines && resize == "width-and-height" && n.multiline && !n.newline)
    n.newline = RestoreLines(texts, n.runs);
  size_t longest = 0;
  for (size_t i = 0; i < n.runs.size(); ++i) {
    const auto& value = n.runs[i].text;
    auto start = value.find_first_not_of(" \t\r\n");
    size_t len =
        start == std::string::npos
            ? 0
            : Codepoints(value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1));
    if (len > longest) {
      longest = len;
      n.baseRun = i;
    }
  }
  const auto& r = n.runs[n.baseRun];
  n.kind = Kind::Text;
  n.textStyle = {{"font-size", Pixels(r.size)}, {r.colorProperty, r.color}};
  for (auto& kv : r.decoration) {
    // Descendants cannot cancel a text decoration painted by their ancestor.
    // A clipped background on the paragraph would also paint through transparent sibling spans.
    if (n.runs.size() > 1 && (kv.first == "text-decoration" || kv.first == "background" ||
                              kv.first == "background-clip" || kv.first == "-webkit-background-clip" ||
                              kv.first == "background-blend-mode"))
      continue;
    n.textStyle[kv.first] = kv.second;
  }
  if (r.weight != 400) n.textStyle["font-weight"] = std::to_string(r.weight);
  if (r.spacing) n.textStyle["letter-spacing"] = Pixels(r.spacing);
  if (tb && tb->lineHeight > 0) n.textStyle["line-height"] = Pixels(tb->lineHeight);
  if (tb && tb->textAlign != TextAlign::Start) {
    n.textStyle["text-align"] = tb->textAlign == TextAlign::Center ? "center"
                                : tb->textAlign == TextAlign::End  ? "right"
                                                                   : "justify";
  }
  if (tb && tb->writingMode == WritingMode::Vertical) n.textStyle["writing-mode"] = "vertical-rl";
  if (tb && tb->paragraphAlign != ParagraphAlign::Near)
    n.textStyle["align-content"] = tb->paragraphAlign == ParagraphAlign::Middle ? "center" : "end";
  std::string shadows;
  for (auto* style : l->styles)
    if (style->nodeType() == NodeType::DropShadowStyle) {
      auto* s = static_cast<const DropShadowStyle*>(style);
      auto col = PaintColor(s->color);
      if (col.empty()) continue;
      if (!shadows.empty()) shadows += ", ";
      shadows += Pixels(s->offsetX) + " " + Pixels(s->offsetY) + " " +
                 Pixels(2 * BlurRadius(s->blurX, s->blurY)) + " " + col;
    }
  if (!shadows.empty()) n.textStyle["text-shadow"] = shadows;
  if (n.opacity < 1) n.textStyle["opacity"] = Alpha(n.opacity);
  if ((n.maxLines || resize != "width-and-height") && tb && std::isfinite(tb->width) &&
      tb->width > 0) {
    n.fixedWidth =
        parentWidth > 0 && tb->width > parentWidth + 1 ? std::ceil(parentWidth) : tb->width;
  } else if (n.maxLines && std::isfinite(l->width) && l->width > 0) {
    n.fixedWidth = l->width;
  } else if (n.multiline && !n.newline)
    n.fixedWidth = std::ceil(n.box.width) + 1;
  // A fixed text area contributes its own height to a hugging parent. Auto-resizing text is
  // measured by its lines, even if an editor also serialized a previously measured box height.
  if (tb && std::isfinite(tb->height) && tb->height > 0 && resize != "height" &&
      resize != "width-and-height") {
    n.fixedHeight = tb->height;
    if (tb->overflow == Overflow::Hidden) n.textStyle["overflow"] = "hidden";
  }
  n.wrap =
      n.fixedWidth && (!tb || tb->wordWrap) && (n.fixedHeight || n.multiline || resize != "none");
  if (n.maxLines) {
    n.wrap = n.multiline = n.maxLines > 1;
    if (n.maxLines == 1) n.newline = false;
  }
  if (!n.flow && !n.fixedWidth)
    n.centeredText =
        (tb && tb->textAlign == TextAlign::Center) ||
        (parentWidth > 0 && std::abs(n.box.x + n.box.width / 2 - parentWidth / 2) < 2 &&
         n.box.width < parentWidth * 0.95f);
  if (!n.wrap && !n.maxLines && parentWidth > 0 && n.box.width > parentWidth + 1)
    diagnostics->diagnostics.push_back("single-line text exceeds parent: " + l->id);
  return true;
}
}  // namespace pagx::d2c
