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
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/ppt/PPTFeatureProbe.h"
#include "pagx/ppt/PPTWriter.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

using pag::FloatNearlyEqual;
using pag::FloatNearlyZero;
using pag::RadiansToDegrees;

namespace {

// Emits the run-level typeface triplet shared by writeParagraphRun and
// writeLineBreak. a:latin covers Latin scripts, a:ea handles East Asian
// (Chinese/Japanese/Korean) ranges, and a:cs covers complex scripts (Arabic,
// Hebrew, Thai, etc.) — without any of them PowerPoint silently falls back to
// the theme font for that script range even when the run carries the right
// typeface on a sibling element.
void WriteRunTypeface(XMLBuilder& out, const std::string& typeface) {
  out.openElement("a:latin").addRequiredAttribute("typeface", typeface).closeElementSelfClosing();
  out.openElement("a:ea").addRequiredAttribute("typeface", typeface).closeElementSelfClosing();
  out.openElement("a:cs").addRequiredAttribute("typeface", typeface).closeElementSelfClosing();
}

// True when any path component of `filePath` is an "emoji:<codepoint>" pseudo-path. Every
// occurrence is inspected rather than only the first, so a directory that merely ends in "emoji:"
// (e.g. "assets/myemoji:cache/emoji:1F923") does not hide the real marker behind it.
bool IsEmojiImagePath(const std::string& filePath) {
  constexpr char marker[] = "emoji:";
  for (auto pos = filePath.find(marker); pos != std::string::npos;
       pos = filePath.find(marker, pos + 1)) {
    if (pos == 0 || filePath[pos - 1] == '/' || filePath[pos - 1] == '\\') {
      return true;
    }
  }
  return false;
}

// PAGX represents color emoji glyphs with an "emoji:<codepoint>" image source. Importing a PAGX
// file may resolve that pseudo-path against the document directory, so IsEmojiImagePath accepts
// the marker at the beginning of a path component. Requiring every authored glyph to carry that
// marker prevents ordinary bitmap fonts and icon glyphs from receiving emoji-only adjustments.
bool HasOnlyEmbeddedEmojiGlyphs(const Text* text) {
  bool hasEmojiGlyph = false;
  for (const auto* run : text->glyphRuns) {
    if (run == nullptr || run->font == nullptr) {
      return false;
    }
    for (auto glyphID : run->glyphs) {
      if (glyphID == 0) {
        return false;
      }
      size_t glyphIndex = static_cast<size_t>(glyphID) - 1;
      if (glyphIndex >= run->font->glyphs.size()) {
        return false;
      }
      const auto* glyph = run->font->glyphs[glyphIndex];
      if (glyph == nullptr || glyph->image == nullptr ||
          !IsEmojiImagePath(glyph->image->filePath)) {
        return false;
      }
      hasEmojiGlyph = true;
    }
  }
  return hasEmojiGlyph;
}

constexpr float LINE_COORDINATE_EPSILON = 0.5f;

void AddDistinctLineCoordinate(std::vector<float>* coordinates, float coordinate) {
  for (float existing : *coordinates) {
    if (std::fabs(existing - coordinate) < LINE_COORDINATE_EPSILON) {
      return;
    }
  }
  coordinates->push_back(coordinate);
}

// Embedded GlyphRun positions are the authoring layout's source of truth. Horizontal glyphs on
// the same visual line share a final baseline (text->renderPosition().y + run->y + positions[i].y),
// even when FontEmbedder split them into several font/bitmap runs. A single embedded baseline is
// especially useful because it proves that the authored text is one line without requiring a
// glyph-to-UTF-8 cluster mapping. Multi-line byte boundaries cannot be reconstructed generically
// from GlyphRun alone (ligatures, BiDi and fallback-font splits make glyph counts differ from
// character counts), so callers retain PowerPoint's bounded-wrap fallback for those cases.
bool HasSingleEmbeddedHorizontalLine(const std::vector<const Text*>& texts) {
  std::vector<float> baselines;
  bool hasRenderedGlyph = false;
  for (const auto* text : texts) {
    if (text == nullptr || text->glyphRuns.empty()) {
      return false;
    }
    bool textHasRenderedGlyph = false;
    for (const auto* run : text->glyphRuns) {
      // A missing position would make every such glyph appear to share run->y and could turn an
      // incomplete multi-line run into a false single-line result. Only trust complete authoring
      // coordinates; the caller will retain bounded PowerPoint wrapping otherwise.
      if (run == nullptr || run->glyphs.empty() || run->positions.size() < run->glyphs.size()) {
        return false;
      }
      for (size_t i = 0; i < run->glyphs.size(); ++i) {
        if (run->glyphs[i] == 0) {
          continue;
        }
        float baseline = text->renderPosition().y + run->y + run->positions[i].y;
        if (!std::isfinite(baseline)) {
          return false;
        }
        AddDistinctLineCoordinate(&baselines, baseline);
        textHasRenderedGlyph = true;
        hasRenderedGlyph = true;
        if (baselines.size() > 1) {
          return false;
        }
      }
    }
    if (!textHasRenderedGlyph) {
      return false;
    }
  }
  return hasRenderedGlyph && baselines.size() == 1;
}

size_t CountNonEmptyLayoutLines(const std::vector<TextLayoutLineInfo>* lines) {
  if (lines == nullptr) {
    return 0;
  }
  size_t count = 0;
  for (const auto& line : *lines) {
    if (line.byteStart < line.byteEnd || line.endsWithEllipsis) {
      ++count;
    }
  }
  return count;
}

}  // namespace

// Returns the baseline of the first rendered glyph in the embedded run coordinate system.
// GlyphRun::positions stores offsets relative to run->y, so this remains valid for both the
// common one-baseline run and a run whose later glyphs move onto subsequent lines.
bool PPTWriter::firstEmbeddedBaselineY(const Text& text, float* baselineY) {
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr) {
      continue;
    }
    for (size_t i = 0; i < run->glyphs.size(); ++i) {
      if (run->glyphs[i] == 0) {
        continue;
      }
      *baselineY = run->y + (i < run->positions.size() ? run->positions[i].y : 0.0f);
      return true;
    }
  }
  return false;
}

void PPTWriter::writeTextAsPath(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                const Matrix& m, float alpha) {
  auto renderPos = text->renderPosition();
  std::vector<GlyphPath> glyphPaths;
  std::vector<GlyphImage> glyphImages;
  ComputeGlyphPathsAndImages(*text, renderPos.x, renderPos.y, &glyphPaths, &glyphImages);
  if (glyphPaths.empty() && glyphImages.empty()) {
    return;
  }

  // ── Bitmap glyphs ─────────────────────────────────────────────────────────
  // Each bitmap glyph is emitted as its own p:pic; the glyph's image lives in
  // pixel coords, so we compose the per-glyph transform with the outer matrix
  // and let DecomposeXform turn the image rect into <a:xfrm>. Per-glyph skew
  // can't be expressed in OOXML and is silently dropped (matches the behaviour
  // for other unsupported transform components elsewhere in this exporter).
  for (const auto& gi : glyphImages) {
    if (!gi.image) {
      continue;
    }
    int imgW = 0;
    int imgH = 0;
    if (!GetImageDimensions(gi.image, &imgW, &imgH) || imgW <= 0 || imgH <= 0) {
      continue;
    }
    std::string relId = _ctx->addImage(gi.image);
    if (relId.empty()) {
      continue;
    }
    Matrix combined = m * gi.transform;
    auto xf =
        DecomposeXform(0.0f, 0.0f, static_cast<float>(imgW), static_cast<float>(imgH), combined);
    beginPicture(out, "GlyphImage");
    out.openElement("p:blipFill").closeElementStart();
    WriteBlip(out, relId, alpha);
    WriteDefaultStretch(out);
    out.closeElement();  // p:blipFill
    endPicture(out, xf);
  }

  if (glyphPaths.empty()) {
    return;
  }

  // Merge all glyph paths into a single compound shape to guarantee baseline
  // alignment.  Per-glyph shapes suffer from independent EMU rounding of offY
  // and extCY, which causes visible baseline jitter on some mobile renderers.
  std::vector<PathContour> allContours;
  for (const auto& gp : glyphPaths) {
    if (!gp.pathData || gp.pathData->isEmpty()) {
      continue;
    }
    AppendTransformedContours(allContours, gp.pathData, gp.transform);
  }

  if (allContours.empty()) {
    return;
  }

  // Compute bounding box using segment endpoints only (polygon approximation).
  // For cubic bezier segments the actual curve may exceed the endpoint hull, but
  // glyph outlines are dense enough that the deviation is negligible in practice.
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  for (const auto& contour : allContours) {
    ExpandBounds(minX, minY, maxX, maxY, contour.start);
    for (const auto& seg : contour.segs) {
      int n = PathData::PointsPerVerb(seg.verb);
      for (int i = 0; i < n; i++) {
        ExpandBounds(minX, minY, maxX, maxY, seg.pts[i]);
      }
    }
  }

  if (maxX <= minX || maxY <= minY) {
    return;
  }

  float boundsW = maxX - minX;
  float boundsH = maxY - minY;

  float sx = 0;
  float sy = 0;
  DecomposeScale(m, &sx, &sy);
  if (sx <= 0) sx = 1.0f;
  if (sy <= 0) sy = 1.0f;

  auto xf = DecomposeXform(minX, minY, boundsW, boundsH, m);
  int64_t pw = std::max(int64_t(1), PxToEMU(boundsW * sx));
  int64_t ph = std::max(int64_t(1), PxToEMU(boundsH * sy));
  float scaledOfsX = minX * sx;
  float scaledOfsY = minY * sy;

  // Always group glyph contours through PrepareContourGroups so that
  // AdjustWindingForEvenOdd normalises every glyph's outer/inner ring
  // orientation (depth-0 outers share the same sign, holes are reversed).
  // Skipping this step — as a previous fast-path did when _bridgeContours was
  // false — let two same-direction outers from neighbouring glyphs cancel
  // under even-odd whenever skew/rotation made them overlap, producing the
  // hollowed-out 'G' seen in the skews row of glyph_run_advanced.
  //
  // Each group (typically one per glyph) becomes its own <p:sp>: that gives
  // every glyph an isolated even-odd fill domain, so overlap between adjacent
  // glyphs cannot collapse one into a hole of another. _bridgeContours still
  // controls whether outer+inner rings inside a single group are stitched via
  // zero-width bridges or emitted as separate sub-paths in the same <a:path>.
  // InlineSegments is safe here because glyph shapes never stroke.
  auto groups = PrepareContourGroups(allContours, FillRule::EvenOdd);
  for (const auto& group : groups) {
    beginShape(out, "Glyph", xf.offX, xf.offY, xf.extCX, xf.extCY, xf.rotation);
    EmitGroupCustGeom(out, allContours, group, pw, ph, sx, sy, scaledOfsX, scaledOfsY,
                      BoundsMarkerStyle::InlineSegments, _bridgeContours);
    writeGlyphShape(out, fs.fill, alpha);
  }
}

PPTWriter::NativeTextGeometry PPTWriter::computeNativeTextGeometry(
    const Text* text, Text* mutableText, const FillStrokeInfo& fs,
    const TextLayoutResult* precomputed) {
  NativeTextGeometry geom;

  // A Text that carries pre-shaped GlyphRuns encodes its placement in the run's
  // pen origin (x, y), exactly like the authoritative writeTextAsPath path,
  // which positions glyphs at text->renderPosition() + run offset via WalkGlyphs
  // and ignores any modifier TextBox. Sibling per-line Texts commonly share a
  // single modifier TextBox while separating their lines purely through
  // run->y (e.g. 27 / 63 / 99 for a 36px line height), so routing them through
  // the TextBox branch below would collapse every line onto the box's single
  // origin. Mirror writeTextAsPath here so native fallback keeps the same
  // vertical layout. Only the first run carries the block-level offset. This only applies to the
  // editable-text mode: outside it a Text with GlyphRuns is emitted as glyph paths and never
  // reaches writeNativeText.
  if (_ignoreGlyphRuns && !text->glyphRuns.empty() && text->glyphRuns.front() != nullptr) {
    const GlyphRun* firstRun = text->glyphRuns.front();
    geom.originFromGlyphRun = true;
    auto renderPos = text->renderPosition();
    auto textBounds = precomputed->getTextBounds(mutableText);
    auto glyphBounds = ComputeGlyphRunTextBounds(*text);
    auto* lines = precomputed->getTextLines(mutableText);
    float embeddedBaseline = 0.0f;
    bool hasRuntimeLineBox =
        fs.textBox != nullptr && fs.textBox->writingMode == WritingMode::Horizontal &&
        fs.textBox->lineHeight > 0 && textBounds.width > 0 && textBounds.height > 0 &&
        lines != nullptr && !lines->empty() && firstEmbeddedBaselineY(*text, &embeddedBaseline);
    if (hasRuntimeLineBox) {
      // The editable-text path deliberately re-shapes Text::text to recover per-Text line-box
      // bounds and line metadata that the embedded-layout fast path does not provide. Keep the
      // embedded advance span for X (it is the authoritative pre-shaped placement).
      //
      // For a fixed-line-height modifier TextBox, layout may split one block across sibling Text
      // nodes. Their embedded baselines share the first line's baseline-to-line-box-top offset,
      // cached before the scope is emitted. Recovering Y from that offset is independent of the
      // runtime fallback font's metrics:
      //
      //   frameTop = embeddedBaseline - firstLineBaselineOffset
      //
      // If no sibling reference carries authored bounds, fall back to aligning the freshly shaped
      // runtime baseline. Either path prevents a block-level GlyphRun::bounds (for example
      // 0,0,440,108 on the first Text of a three-line block) from becoming that Text's own
      // 108px-high PowerPoint frame.
      auto baselineOffset = _embeddedBaselineOffsets.find(fs.textBox);
      if (baselineOffset != _embeddedBaselineOffsets.end()) {
        geom.posY = renderPos.y + embeddedBaseline - baselineOffset->second;
      } else {
        geom.posY = renderPos.y + textBounds.y + embeddedBaseline - lines->front().baselineY;
      }
      geom.posX = renderPos.x + (glyphBounds.width > 0 ? glyphBounds.x : textBounds.x);
      geom.estWidth = glyphBounds.width > 0 ? glyphBounds.width : textBounds.width;
      geom.estHeight = textBounds.height;
      geom.frameUsesLineBox = true;
    } else if (glyphBounds.width > 0 && glyphBounds.height > 0) {
      // No layout-computed perTextBounds (embedded glyph runs skip the layout
      // pass, so getTextBounds is empty), or the TextBox uses automatic line height. Derive the
      // box directly from the pre-shaped runs: advance-width span + authored linebox/ink height,
      // in the Text's local space. Keeping this path for automatic line height avoids changing
      // the geometry of ordinary single-line titles merely because editable export re-shaped
      // their readable content.
      geom.posX = renderPos.x + glyphBounds.x;
      geom.posY = renderPos.y + glyphBounds.y;
      geom.estWidth = glyphBounds.width;
      geom.estHeight = glyphBounds.height;
      // ComputeGlyphRunTextBounds falls back to glyph ink when no authored
      // bounds exist. Only a real authored height is a line box in which
      // paragraphAlign should be re-applied by PowerPoint.
      for (const auto* run : text->glyphRuns) {
        if (run != nullptr && run->bounds.height > 0) {
          geom.frameUsesLineBox = true;
          break;
        }
      }
    } else if (textBounds.width > 0 && textBounds.height > 0) {
      // Bitmap glyphs commonly have no authored run bounds and no vector
      // outline from which ComputeGlyphRunTextBounds can derive a height. The
      // horizontal advance span is still authoritative (for example an emoji
      // fallback run may begin at positions[0].x = 160), while the freshly
      // shaped editable text supplies a usable line box. Align that line box
      // to the embedded baseline instead of treating GlyphRun::y as its top.
      float embeddedBaseline = 0.0f;
      bool hasEmbeddedBaseline =
          lines != nullptr && !lines->empty() && firstEmbeddedBaselineY(*text, &embeddedBaseline);
      geom.posX =
          renderPos.x + (glyphBounds.width > 0 ? glyphBounds.x : firstRun->x + textBounds.x);
      geom.posY = hasEmbeddedBaseline
                      ? renderPos.y + textBounds.y + embeddedBaseline - lines->front().baselineY
                      : renderPos.y + firstRun->y + textBounds.y;
      geom.estWidth = glyphBounds.width > 0 ? glyphBounds.width : textBounds.width;
      geom.estHeight = textBounds.height;
    } else {
      // Last-resort estimate when the runs carry no usable glyph metrics
      // (e.g. font glyph list unavailable): fall back to a font-size guess.
      float effectiveFontSize = text->renderFontSize();
      geom.estWidth =
          static_cast<float>(CountUTF8Characters(text->text)) * effectiveFontSize * 0.6f;
      geom.estHeight = effectiveFontSize * 1.4f;
      geom.posX = renderPos.x + firstRun->x;
      geom.posY = renderPos.y + firstRun->y - effectiveFontSize * 0.85f;
    }
    return geom;
  }

  float boxWidth = fs.textBox ? EffectiveTextBoxWidth(fs.textBox) : NAN;
  float boxHeight = fs.textBox ? EffectiveTextBoxHeight(fs.textBox) : NAN;
  bool hasTextBox = fs.textBox && !std::isnan(boxWidth) && boxWidth > 0;

  if (hasTextBox) {
    geom.posX = fs.textBox->renderPosition().x;
    geom.posY = fs.textBox->renderPosition().y;
    geom.estWidth = boxWidth;
    geom.estHeight =
        (!std::isnan(boxHeight) && boxHeight > 0) ? boxHeight : text->renderFontSize() * 1.4f;
    return geom;
  }

  auto textBounds = precomputed->getTextBounds(mutableText);
  if (textBounds.width > 0 && textBounds.height > 0) {
    geom.posX = text->renderPosition().x + textBounds.x;
    geom.posY = text->renderPosition().y + textBounds.y;
    geom.estWidth = textBounds.width;
    geom.estHeight = textBounds.height;
    return geom;
  }

  // Fallback when layout produced no usable bounds (e.g. font metrics missing):
  // estimate from font size and adjust for the textAnchor that the missing
  // layout would otherwise apply. Use renderFontSize() so that a text shrunk
  // via textScale to fit dual-axis constraints still estimates correctly.
  float effectiveFontSize = text->renderFontSize();
  geom.estWidth = static_cast<float>(CountUTF8Characters(text->text)) * effectiveFontSize * 0.6f;
  geom.estHeight = effectiveFontSize * 1.4f;
  geom.posX = text->renderPosition().x;
  geom.posY = text->renderPosition().y - effectiveFontSize * 0.85f;
  if (text->textAnchor == TextAnchor::Center) {
    geom.posX -= geom.estWidth / 2.0f;
  } else if (text->textAnchor == TextAnchor::End) {
    geom.posX -= geom.estWidth;
  }
  return geom;
}

void PPTWriter::emitTextShapeEnvelope(XMLBuilder& out, const Xform& xf, const TextBox* textBox,
                                      const char* wrap, bool suppressBoxLayout,
                                      bool includeParagraphAnchor) {
  int id = _ctx->nextShapeId();
  out.openElement("p:sp").closeElementStart();
  out.openElement("p:nvSpPr").closeElementStart();
  out.openElement("p:cNvPr")
      .addRequiredAttribute("id", id)
      .addRequiredAttribute("name", "TextBox")
      .closeElementSelfClosing();
  out.openElement("p:cNvSpPr").addRequiredAttribute("txBox", "1").closeElementSelfClosing();
  out.openElement("p:nvPr").closeElementSelfClosing();
  out.closeElement();  // p:nvSpPr

  out.openElement("p:spPr").closeElementStart();
  WriteXfrm(out, xf);
  out.openElement("a:prstGeom").addRequiredAttribute("prst", "rect").closeElementStart();
  out.openElement("a:avLst").closeElementSelfClosing();
  out.closeElement();
  out.openElement("a:noFill").closeElementSelfClosing();
  out.openElement("a:ln").closeElementStart();
  out.openElement("a:noFill").closeElementSelfClosing();
  out.closeElement();
  // Shadow effects on the surrounding p:spPr would apply to the text-box rectangle
  // rather than the text itself; callers emit them inside a:rPr below so the
  // shadow follows the actual glyph outlines.
  out.closeElement();  // p:spPr

  out.openElement("p:txBody").closeElementStart();
  // Map TextBox->padding onto <a:bodyPr> insets so PowerPoint lays out the
  // text inside the same inner rectangle that PAGX used during layout
  // (MakeTextBoxParams already shrinks the layout width/height by padding).
  // OOXML's default insets are non-zero, so we always emit explicit values
  // -- zeros for standalone text (no TextBox parent) and for TextBoxes with
  // zero padding, to preserve the pre-padding-support behavior.
  // When suppressBoxLayout is set the frame is already anchored to the glyph
  // pen origin (which the box padding was baked into during shaping), so the
  // insets are forced to zero to avoid indenting the text a second time.
  int64_t lIns = 0, tIns = 0, rIns = 0, bIns = 0;
  if (textBox && !suppressBoxLayout) {
    lIns = PxToEMU(textBox->padding.left);
    tIns = PxToEMU(textBox->padding.top);
    rIns = PxToEMU(textBox->padding.right);
    bIns = PxToEMU(textBox->padding.bottom);
  }
  out.openElement("a:bodyPr")
      .addRequiredAttribute("wrap", wrap)
      .addRequiredAttribute("lIns", lIns)
      .addRequiredAttribute("tIns", tIns)
      .addRequiredAttribute("rIns", rIns)
      .addRequiredAttribute("bIns", bIns);
  AddBodyPrAttrsForTextBox(out, textBox, includeParagraphAnchor, !suppressBoxLayout);
  out.closeElementSelfClosing();
  out.openElement("a:lstStyle").closeElementSelfClosing();
}

void PPTWriter::emitNativeTextShapeFrame(XMLBuilder& out, const Matrix& m,
                                         const NativeTextGeometry& geom, const TextBox* textBox,
                                         bool disableAutoWrap) {
  auto xf = DecomposeXform(geom.posX, geom.posY, geom.estWidth, geom.estHeight, m);
  // A fixed inline extent remains a wrapping boundary unless the caller has an authoritative
  // reason to disable PowerPoint's metric-dependent wrapping: PAGX supplied explicit line
  // boundaries, wordWrap is false, or complete embedded positions prove an authored single line.
  bool hasInlineExtent = false;
  if (textBox != nullptr) {
    float inlineExtent = textBox->writingMode == WritingMode::Vertical
                             ? EffectiveTextBoxHeight(textBox)
                             : EffectiveTextBoxWidth(textBox);
    hasInlineExtent = !std::isnan(inlineExtent) && inlineExtent > 0;
  }
  // Justify alignment requires PowerPoint to know a target line width; with
  // wrap="none" the text is unbounded so PPT silently falls back to start
  // alignment. Force wrap="square" in that case so PPT can justify within the
  // shape's text area even when the box itself is auto-sized. A glyph-origin
  // frame never emits algn (the pen origin already encodes the alignment), so
  // it needs no such fallback.
  bool justifyAlign =
      textBox != nullptr && textBox->textAlign == TextAlign::Justify && !geom.originFromGlyphRun;
  const char* wrap = (justifyAlign || (!disableAutoWrap && hasInlineExtent)) ? "square" : "none";
  emitTextShapeEnvelope(out, xf, textBox, wrap, geom.originFromGlyphRun,
                        !geom.originFromGlyphRun || geom.frameUsesLineBox);
}

void PPTWriter::emitNativeTextBody(XMLBuilder& out, const Text* text,
                                   const std::vector<TextLayoutLineInfo>* lines,
                                   const PPTRunStyle& style, int64_t lnSpcPts, bool rtl,
                                   bool useLineLayout, int64_t defTabSzEMU) {
  if (useLineLayout) {
    // Emit ALL visual lines inside a single <a:p> separated by soft <a:br/>
    // breaks. OOXML's algn="just" never justifies the last line of a
    // paragraph, so isolating each line in its own paragraph would disable
    // justify entirely; soft breaks within one paragraph make all lines
    // except the semantically last participate in justify.
    out.openElement("a:p").closeElementStart();
    WriteParagraphProperties(out, style.algn, lnSpcPts, rtl, defTabSzEMU);

    // TextLayout's per-Text line metadata only records lines that contributed
    // glyphs, so empty lines (created by consecutive '\n') don't appear in
    // `*lines`. Reconstruct them here by counting '\n' characters in the
    // source text between consecutive non-empty line entries: each '\n' is a
    // separate <a:br/>, so `Hg\n\nAB` produces two breaks (one empty middle
    // line) instead of collapsing into "Hg<br/>AB" (single break, no empty
    // line) which is what the previous filter-and-skip path emitted.
    bool wroteAny = false;
    bool prevHasRange = false;
    size_t prevByteEnd = 0;
    for (const auto& lineInfo : *lines) {
      bool hasRange = lineInfo.byteStart < lineInfo.byteEnd;
      if (!hasRange && !lineInfo.endsWithEllipsis) {
        continue;
      }
      if (wroteAny) {
        size_t emitted = 0;
        if (prevHasRange && hasRange) {
          emitted =
              writeNewlineBreaksInRange(out, text->text, prevByteEnd, lineInfo.byteStart, style);
        }
        if (emitted == 0) {
          // Auto-wrap (no source '\n' between entries): still need one break
          // to move PowerPoint onto the next visual line. A line that kept
          // none of its text has no byte range to walk, and one break is all
          // a line boundary needs.
          writeLineBreak(out, style);
        }
      } else if (hasRange) {
        // Leading '\n's before the first non-empty line.
        writeNewlineBreaksInRange(out, text->text, 0, lineInfo.byteStart, style);
      }
      std::string line = {};
      if (hasRange) {
        line = text->text.substr(lineInfo.byteStart, lineInfo.byteEnd - lineInfo.byteStart);
      }
      if (lineInfo.endsWithEllipsis) {
        line += lineInfo.ellipsisUsesDots ? "..." : "…";
      }
      if (!line.empty()) {
        writeParagraphRun(out, line, style);
      }
      prevByteEnd = lineInfo.byteEnd;
      prevHasRange = hasRange;
      wroteAny = true;
    }
    if (wroteAny) {
      // Trailing '\n's after the last non-empty line: each becomes an empty
      // bottom line, matching the source text shape. A last line that kept
      // none of its text leaves no position to walk from.
      if (prevHasRange) {
        writeNewlineBreaksInRange(out, text->text, prevByteEnd, text->text.size(), style);
      }
    } else {
      // Text consists solely of '\n's (no non-empty lines were emitted): walk
      // the entire string so every '\n' still produces an empty line in the
      // output paragraph.
      writeNewlineBreaksInRange(out, text->text, 0, text->text.size(), style);
    }
    out.closeElement();  // a:p
    return;
  }

  const std::string& remaining = text->text;
  size_t pos = 0;
  while (pos <= remaining.size()) {
    size_t nl = remaining.find('\n', pos);
    std::string line =
        (nl == std::string::npos) ? remaining.substr(pos) : remaining.substr(pos, nl - pos);
    writeParagraph(out, line, style, lnSpcPts, rtl, defTabSzEMU);
    if (nl == std::string::npos) {
      break;
    }
    pos = nl + 1;
  }
}

void PPTWriter::writeNativeText(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                const Matrix& m, float alpha, const TextLayoutResult* precomputed) {
  if (text->text.empty()) {
    return;
  }

  auto* mutableText = const_cast<Text*>(text);
  float boxWidth = fs.textBox ? EffectiveTextBoxWidth(fs.textBox) : NAN;
  bool hasTextBox = fs.textBox && !std::isnan(boxWidth) && boxWidth > 0;
  bool isVertical = fs.textBox && fs.textBox->writingMode == WritingMode::Vertical;

  TextLayoutResult localResult;
  if (!precomputed) {
    auto params = hasTextBox ? MakeTextBoxParams(fs.textBox) : MakeStandaloneParams(text);
    // --ppt-ignore-glyphruns requests editable native text. Re-shape the readable Text content
    // even when GlyphRuns are present so the native frame gets real per-Text line-box/baseline
    // metadata; computeNativeTextGeometry still uses the embedded advances and pen origin for
    // authoritative placement.
    localResult = TextLayout::Layout({{mutableText, MakeGlyphParams(mutableText)}}, params,
                                     _layoutContext, !_ignoreGlyphRuns);
    precomputed = &localResult;
  }
  auto* lines = precomputed->getTextLines(mutableText);

  // Embedded GlyphRun data is authoritative for PAGX rendering, so TextLayout::Layout normally
  // returns only its stored bounds. Native PPT text cannot replay those glyph IDs; reshape the
  // editable Text attributes here as a best-effort source of byte ranges. Embedded positions are
  // checked separately below before those environment-dependent ranges are allowed to disable
  // PowerPoint's bounded fallback.
  TextLayoutResult editableTextResult;
  if (lines == nullptr) {
    auto params = hasTextBox ? MakeTextBoxParams(fs.textBox) : MakeStandaloneParams(text);
    editableTextResult = TextLayout::Layout({{mutableText, MakeGlyphParams(mutableText)}}, params,
                                            _layoutContext, false);
    lines = editableTextResult.getTextLines(mutableText);
  }

  auto geom = computeNativeTextGeometry(text, mutableText, fs, precomputed);

  // Line byte ranges are emitted as soft <a:br/> breaks within one paragraph. For ordinary text
  // they come from the same PAGX layout that renders the document and are authoritative. For
  // embedded text, fresh shaping is only a best-effort editable fallback and is validated against
  // the authoring positions below.
  bool useLineLayout = (lines != nullptr) && !lines->empty();
  bool hasEmbeddedGlyphRuns = !text->glyphRuns.empty();
  bool hasSingleEmbeddedLine = hasEmbeddedGlyphRuns && !isVertical &&
                               HasSingleEmbeddedHorizontalLine(std::vector<const Text*>{text});
  // If the embedded authoring data proves this is a single line but the export environment's
  // fallback font wrapped it, those fresh byte ranges are not authoritative. Stream the readable
  // text without inferred soft breaks and keep PowerPoint wrapping disabled so the authored
  // single-line contract wins.
  if (hasSingleEmbeddedLine && CountNonEmptyLayoutLines(lines) != 1) {
    useLineLayout = false;
  }
  // Only an explicit wordWrap=false contract or complete embedded positions proving one authored
  // line are strong enough to disable PowerPoint's bounded fallback. Even ordinary PAGX line
  // metadata can be platform-dependent when the export host lacks the authored font.
  bool disableAutoWrap = (fs.textBox != nullptr && !fs.textBox->wordWrap) || hasSingleEmbeddedLine;

  emitNativeTextShapeFrame(out, m, geom, fs.textBox, disableAutoWrap);

  // Paragraph base direction by UBA P2/P3. Emitted via pPr@rtl so PowerPoint
  // runs BiDi with the correct base direction and reproduces the same visual
  // ordering as the PAGX renderer (which uses ICU with the same rule). Vertical
  // writing mode ignores rtl per OOXML, so there's no harm in computing it in
  // all cases.
  bool rtl = HasRTLParagraphBase(text->text);

  PPTRunStyle style = BuildRunStyle(text, fs.fill, fs.stroke, alpha);
  // TextAnchor / TextAlign use logical "Start"/"End" names; resolve them to a
  // physical edge based on the paragraph base direction so that an RTL
  // paragraph aligns to the right edge of its frame for Start (the default)
  // and to the left for End. Center / Justify are direction-symmetric.
  // OOXML's default algn is "l", so we leave style.algn as nullptr for the
  // physical-Start case and emit explicit "r" only for the physical-End case.
  // When the shape frame is anchored to the GlyphRun pen origin, the modifier
  // TextBox's horizontal alignment (and the Text's own anchor) is already baked
  // into that origin — the frame's left edge sits exactly where the first glyph
  // starts. Re-emitting an OOXML algn here would center/right-align the text a
  // second time inside the frame, so leave algn at its default (left) and let
  // the origin do the positioning.
  if (!geom.originFromGlyphRun) {
    switch (ResolveLogicalAnchor(text->textAnchor, rtl)) {
      case TextAnchor::Center:
        style.algn = "ctr";
        break;
      case TextAnchor::End:
        style.algn = "r";
        break;
      case TextAnchor::Start:
      default:
        break;
    }
    if (fs.textBox) {
      switch (ResolveLogicalAlign(fs.textBox->textAlign, rtl)) {
        case TextAlign::Center:
          style.algn = "ctr";
          break;
        case TextAlign::End:
          style.algn = "r";
          break;
        case TextAlign::Justify:
          style.algn = "just";
          break;
        case TextAlign::Start:
        default:
          style.algn = nullptr;
          break;
      }
    }
  }
  // PAGX lineHeight maps onto OOXML <a:lnSpc> in both writing modes: in horizontal mode each
  // "line" is a row so lnSpc is the row pitch (vertical advance), in eaVert each "line" is a
  // column so lnSpc is the column pitch (horizontal advance). The earlier code skipped this in
  // vertical mode under the assumption that lnSpc only ever drives the inline axis, which left
  // PowerPoint to fall back to its default ~1.2x font-size column width regardless of the
  // PAGX-authored lineHeight.
  int64_t lnSpcPts = fs.textBox ? LineHeightToSpcPts(fs.textBox->lineHeight) : 0;

  // Vertical writing mode ignores BiDi base direction; suppress the rtl
  // attribute so PowerPoint doesn't emit a spurious warning for eaVert text.
  bool emitRtl = rtl && !isVertical;

  // PAGX advances `\t` to the next multiple of `4 * fontSize` pixels; emit
  // the matching <a:pPr defTabSz="..."> so PowerPoint reproduces the same tab
  // stops instead of the master's 1-inch fallback. Skip the override entirely
  // when the source has no tab characters: the default is already correct
  // and the extra attribute would just add XML noise.
  int64_t defTabSzEMU =
      (text->text.find('\t') != std::string::npos) ? PagxTabSizeEMU(text->renderFontSize()) : 0;

  emitNativeTextBody(out, text, lines, style, lnSpcPts, emitRtl, useLineLayout, defTabSzEMU);

  out.closeElement();  // p:txBody
  out.closeElement();  // p:sp
}

void PPTWriter::writeParagraphRun(XMLBuilder& out, const std::string& runText,
                                  const PPTRunStyle& style) {
  out.openElement("a:r").closeElementStart();
  out.openElement("a:rPr")
      .addRequiredAttribute("lang", DetectTextLang(runText))
      .addRequiredAttribute("sz", style.fontSize);
  if (style.hasBold) {
    out.addRequiredAttribute("b", "1");
  }
  if (style.hasItalic) {
    out.addRequiredAttribute("i", "1");
  }
  if (style.hasLetterSpacing) {
    out.addRequiredAttribute("spc", style.letterSpc);
  }
  if (style.baseline != 0) {
    out.addRequiredAttribute("baseline", style.baseline);
  }
  out.closeElementStart();
  // OOXML rPr child order is: a:ln, then EG_FillProperties, then a:effectLst,
  // then a:latin/a:ea. Emit the stroke first so the run carries both an
  // outline and a fill in a single text shape — this matches the PAGX
  // painter sequence (Fill then Stroke) without requiring a stacked second
  // shape that would otherwise cover the gradient text in renderers that do
  // not honour <a:noFill/> inside an rPr (notably LibreOffice).
  if (style.stroke) {
    writeStroke(out, style.stroke, style.strokeAlpha);
  }
  if (style.hasFillColor) {
    // For gradient fills, shape bounds are unknown at the run level; pass an empty
    // rect so writeColorSource falls back to the gradient's own coordinate space.
    writeColorSource(out, style.fillColor, style.fillAlpha);
  } else if (style.stroke) {
    // Stroke-only run: emit a fully transparent solid fill so the underlying
    // text from a previous Fill painter (rendered in a separate p:sp at the
    // same coordinates) shows through. <a:noFill/> would be the spec-correct
    // way to express "no glyph fill", but LibreOffice renders it as the
    // default theme colour (black) which hides the gradient text below.
    writeSolidColorFill(out, Color{0.0f, 0.0f, 0.0f, 0.0f}, 1.0f);
  }
  if (!style.typeface.empty()) {
    WriteRunTypeface(out, style.typeface);
  }
  out.closeElement();  // a:rPr
  out.openElement("a:t").closeElementStart();
  out.addTextContent(runText);
  out.closeElement();  // a:t
  out.closeElement();  // a:r
}

void PPTWriter::writeLineBreak(XMLBuilder& out, const PPTRunStyle& style) {
  // <a:br><a:rPr sz="..."/></a:br> — the rPr controls the line-height of the
  // break so it matches the surrounding text size (PowerPoint otherwise uses
  // its default body font size, producing visibly mismatched line spacing).
  out.openElement("a:br").closeElementStart();
  out.openElement("a:rPr")
      .addRequiredAttribute("lang", "en-US")
      .addRequiredAttribute("sz", style.fontSize);
  if (style.hasBold) {
    out.addRequiredAttribute("b", "1");
  }
  if (style.hasItalic) {
    out.addRequiredAttribute("i", "1");
  }
  if (!style.typeface.empty()) {
    out.closeElementStart();
    WriteRunTypeface(out, style.typeface);
    out.closeElement();  // a:rPr
  } else {
    out.closeElementSelfClosing();
  }
  out.closeElement();  // a:br
}

size_t PPTWriter::writeNewlineBreaksInRange(XMLBuilder& out, const std::string& source,
                                            size_t start, size_t end, const PPTRunStyle& style) {
  size_t emitted = 0;
  if (end > source.size()) {
    end = source.size();
  }
  for (size_t pos = start; pos < end; ++pos) {
    if (source[pos] == '\n') {
      writeLineBreak(out, style);
      ++emitted;
    }
  }
  return emitted;
}

size_t PPTWriter::writeNewlineBreaksAcrossRuns(ParagraphEmitter& emitter,
                                               const std::vector<RichTextRun>& runs,
                                               const std::vector<PPTRunStyle>& runStyles,
                                               size_t startRun, size_t startByte, size_t endRun,
                                               size_t endByte) {
  size_t emitted = 0;
  for (size_t r = startRun; r <= endRun && r < runs.size(); ++r) {
    const std::string& text = runs[r].text->text;
    size_t s = (r == startRun) ? startByte : 0;
    size_t e = (r == endRun) ? endByte : text.size();
    if (e > text.size()) {
      e = text.size();
    }
    for (size_t pos = s; pos < e; ++pos) {
      if (text[pos] == '\n') {
        emitter.emitLineBreak(runStyles[r]);
        ++emitted;
      }
    }
  }
  return emitted;
}

void PPTWriter::writeParagraph(XMLBuilder& out, const std::string& lineText,
                               const PPTRunStyle& style, int64_t lnSpcPts, bool rtl,
                               int64_t defTabSzEMU) {
  out.openElement("a:p").closeElementStart();
  WriteParagraphProperties(out, style.algn, lnSpcPts, rtl, defTabSzEMU);
  writeParagraphRun(out, lineText, style);
  out.closeElement();  // a:p
}

// ── TextBox group ──────────────────────────────────────────────────────────

// CollectRichTextRuns and the line-entry stable-sort comparator are provided
// by ExporterUtils.h (templated so SVG and PPT share the same walk and sort).

void PPTWriter::ParagraphEmitter::writePPr() {
  WriteParagraphProperties(out, algn, lnSpcPts, rtl, defTabSzEMU);
}

void PPTWriter::ParagraphEmitter::openParagraph() {
  out.openElement("a:p").closeElementStart();
  writePPr();
  paragraphOpen = true;
}

void PPTWriter::ParagraphEmitter::closeParagraph() {
  if (paragraphOpen) {
    out.closeElement();  // a:p
    paragraphOpen = false;
  }
}

void PPTWriter::ParagraphEmitter::emitRun(const std::string& fragment, const PPTRunStyle& style) {
  if (fragment.empty()) {
    return;
  }
  if (!paragraphOpen) {
    openParagraph();
  }
  writer->writeParagraphRun(out, fragment, style);
}

void PPTWriter::ParagraphEmitter::emitLineBreak(const PPTRunStyle& style) {
  writer->writeLineBreak(out, style);
}

void PPTWriter::emitTextBoxShapeFrame(XMLBuilder& out, const TextBox* box, const Matrix& transform,
                                      float estWidth, float estHeight, bool disableAutoWrap) {
  // `transform` already incorporates BuildGroupMatrix(box) (applied by the
  // caller in writeElements), so the local origin here is (0, 0). Adding
  // box->position again would double-offset the shape, pushing the text-box
  // away from the centered position the layout assigned to it.
  //
  // Anchor mode: when the box is authored with width="0" (or height="0"), the
  // box position marks an *anchor point* and textAlign / paragraphAlign select
  // which side of the rendered text sits on it. The shape envelope is sized
  // to the actual text bounds (estWidth/estHeight), so to honour the anchor
  // we shift the shape's local origin instead of relying on PPT's in-shape
  // alignment (which would be a no-op when the shape is exactly text-sized).
  // EffectiveTextBoxWidth returns 0 only for the explicit "0" case (NaN means
  // "auto-resolve from layout bounds"), so testing the raw box->width keeps
  // the auto-measured-one-axis path (Box Q / Box R) on the default branch.
  bool widthAnchor = !std::isnan(box->width) && box->width == 0.0f;
  bool heightAnchor = !std::isnan(box->height) && box->height == 0.0f;
  bool isVertical = box->writingMode == WritingMode::Vertical;
  // OOXML's bodyPr@anchor (paragraphAlign) describes block-axis placement,
  // bodyPr child algn (textAlign) inline-axis. In horizontal writing the
  // inline axis is X and block axis is Y; in eaVert they swap.
  float anchorOffsetX = 0.0f;
  float anchorOffsetY = 0.0f;
  // Inline-axis anchor: textAlign decides which side of the text sits on the
  // anchor. In horizontal writing this drives X; in vertical writing it
  // drives the column's vertical flow (Y) instead.
  bool inlineAnchor = isVertical ? heightAnchor : widthAnchor;
  if (inlineAnchor) {
    if (box->textAlign == TextAlign::Center) {
      (isVertical ? anchorOffsetY : anchorOffsetX) = -(isVertical ? estHeight : estWidth) / 2.0f;
    } else if (box->textAlign == TextAlign::End) {
      (isVertical ? anchorOffsetY : anchorOffsetX) = -(isVertical ? estHeight : estWidth);
    }
    // Justify on a zero-extent box has no target width to distribute against
    // and falls back to Start, matching the PAGX renderer.
  }
  // Block-axis anchor: paragraphAlign decides top/centre/bottom (horizontal)
  // or right/centre/left of the column block (eaVert).
  bool blockAnchor = isVertical ? widthAnchor : heightAnchor;
  if (blockAnchor) {
    if (box->paragraphAlign == ParagraphAlign::Middle) {
      (isVertical ? anchorOffsetX : anchorOffsetY) = -(isVertical ? estWidth : estHeight) / 2.0f;
    } else if (box->paragraphAlign == ParagraphAlign::Far) {
      (isVertical ? anchorOffsetX : anchorOffsetY) = -(isVertical ? estWidth : estHeight);
    }
  }
  auto xf = DecomposeXform(anchorOffsetX, anchorOffsetY, estWidth, estHeight, transform);
  // Preserve the authored inline wrapping boundary unless the caller has an authoritative reason
  // to disable PowerPoint's independent wrapping pass.
  float inlineExtent = isVertical ? EffectiveTextBoxHeight(box) : EffectiveTextBoxWidth(box);
  bool hasInlineExtent = !std::isnan(inlineExtent) && inlineExtent > 0;
  // Justify alignment requires PowerPoint to know a target line width; with
  // wrap="none" the text is unbounded so PPT silently falls back to start
  // alignment. Force wrap="square" in that case so PPT can justify within the
  // shape's text area even when the box is auto-sized in the inline axis.
  bool justifyAlign = box->textAlign == TextAlign::Justify;
  const char* wrap = (justifyAlign || (!disableAutoWrap && hasInlineExtent)) ? "square" : "none";
  emitTextShapeEnvelope(out, xf, box, wrap);
}

void PPTWriter::emitTextBoxBody(const std::vector<RichTextRun>& runs,
                                const std::vector<PPTRunStyle>& runStyles,
                                std::vector<LineEntry>& lineEntries, bool useLineLayout,
                                ParagraphEmitter& emitter) {
  if (useLineLayout) {
    // Stable-sort entries by baselineY so that runs from different Text
    // elements sharing the same visual line stay in source order (rich text
    // flows left-to-right within a baseline). Then group consecutive entries
    // with matching baselineY into one visual line.
    std::stable_sort(lineEntries.begin(), lineEntries.end(),
                     LineEntryBaselineYLess<PPTWriter::LineEntry>);
    constexpr float baselineEpsilon = 0.5f;

    // Group entries by baseline into visual lines. Each visual line carries
    // all runs that contribute glyphs to that baseline (for rich text on the
    // same line).
    std::vector<std::vector<size_t>> visualLines;
    {
      size_t i = 0;
      while (i < lineEntries.size()) {
        float baseline = lineEntries[i].baselineY;
        visualLines.emplace_back();
        while (i < lineEntries.size() &&
               std::fabs(lineEntries[i].baselineY - baseline) < baselineEpsilon) {
          visualLines.back().push_back(i);
          ++i;
        }
      }
    }

    // Emit ALL visual lines inside a single <a:p> separated by soft <a:br/>
    // breaks (rather than one <a:p> per line). This is required for justify
    // alignment to behave: OOXML's algn="just" never justifies the last line
    // of a paragraph, so isolating each visual line in its own paragraph
    // turns every line into a "last line" and disables justify entirely.
    // Soft breaks within a single paragraph make all lines except the
    // semantically last one participate in justify.
    emitter.openParagraph();
    if (visualLines.empty()) {
      emitter.closeParagraph();
      return;
    }

    // Leading '\n' before the first non-empty visual line: each one becomes
    // an empty line at the top of the paragraph. The very first <a:br/>
    // moves the cursor off the implicit "line 0" of the paragraph; subsequent
    // ones add additional empty lines.
    const auto& firstLineEntries = visualLines.front();
    const auto& firstEntry = lineEntries[firstLineEntries.front()];
    writeNewlineBreaksAcrossRuns(emitter, runs, runStyles, 0, 0, firstEntry.runIndex,
                                 firstEntry.byteStart);

    for (size_t li = 0; li < visualLines.size(); ++li) {
      for (size_t entryIdx : visualLines[li]) {
        const auto& entry = lineEntries[entryIdx];
        const std::string& src = runs[entry.runIndex].text->text;
        std::string fragment = {};
        if (entry.byteStart < entry.byteEnd) {
          fragment = src.substr(entry.byteStart, entry.byteEnd - entry.byteStart);
        }
        if (entry.endsWithEllipsis) {
          fragment += entry.ellipsisUsesDots ? "..." : "…";
        }
        emitter.emitRun(fragment, runStyles[entry.runIndex]);
      }
      if (li + 1 < visualLines.size()) {
        const auto& lastEntry = lineEntries[visualLines[li].back()];
        const auto& nextFirstEntry = lineEntries[visualLines[li + 1].front()];
        size_t emitted = 0;
        if (lastEntry.byteStart < lastEntry.byteEnd &&
            nextFirstEntry.byteStart < nextFirstEntry.byteEnd) {
          emitted = writeNewlineBreaksAcrossRuns(emitter, runs, runStyles, lastEntry.runIndex,
                                                 lastEntry.byteEnd, nextFirstEntry.runIndex,
                                                 nextFirstEntry.byteStart);
        }
        if (emitted == 0) {
          // PAGX wrapped mid-text without a source '\n' (auto word-wrap): the
          // following line still needs a <a:br/> to start on a new line. Use
          // the next line's run style so the break height matches the line
          // it terminates into. A line that kept none of its text has no byte
          // range to walk, and one break is all a line boundary needs.
          emitter.emitLineBreak(runStyles[nextFirstEntry.runIndex]);
        }
      }
    }

    // Trailing '\n' after the last entry: each one produces an empty trailing
    // line, mirroring the leading-'\n' behaviour above.
    if (!runs.empty()) {
      const auto& lastEntry = lineEntries[visualLines.back().back()];
      if (lastEntry.byteStart < lastEntry.byteEnd) {
        writeNewlineBreaksAcrossRuns(emitter, runs, runStyles, lastEntry.runIndex,
                                     lastEntry.byteEnd, runs.size() - 1,
                                     runs.back().text->text.size());
      }
    }

    emitter.closeParagraph();
    return;
  }

  // Fallback path: stream runs into paragraphs, splitting only on '\n'. A
  // single Text element may carry multiple newlines internally, in which
  // case it contributes to several consecutive paragraphs. PowerPoint
  // performs its own wrapping inside the shape if a paragraph exceeds the
  // box width.
  for (size_t i = 0; i < runs.size(); ++i) {
    const std::string& s = runs[i].text->text;
    const auto& rs = runStyles[i];
    size_t pos = 0;
    while (pos <= s.size()) {
      size_t nl = s.find('\n', pos);
      if (nl == std::string::npos) {
        emitter.emitRun(s.substr(pos), rs);
        break;
      }
      emitter.emitRun(s.substr(pos, nl - pos), rs);
      // Newline terminates the current paragraph; if the paragraph is still
      // empty (e.g. consecutive '\n's), open and immediately close it so the
      // blank line is preserved.
      if (!emitter.paragraphOpen) {
        emitter.openParagraph();
      }
      emitter.closeParagraph();
      pos = nl + 1;
    }
  }
  emitter.closeParagraph();
}

void PPTWriter::writeTextBoxGroup(XMLBuilder& out, const Group* textBox,
                                  const std::vector<Element*>& elements, const Matrix& transform,
                                  float alpha) {
  auto* box = static_cast<const TextBox*>(textBox);
  auto topLevelFs = CollectFillStroke(elements);

  std::vector<RichTextRun> runs;
  CollectRichTextRuns(elements, topLevelFs.fill, topLevelFs.stroke, runs);
  if (runs.empty()) {
    return;
  }
  bool isVertical = box->writingMode == WritingMode::Vertical;

  // Run a layout pass to obtain the textbox's resolved bounds AND its
  // per-Text line-break decisions. We use those line breaks as paragraph
  // boundaries below so PowerPoint reproduces the same wrapping that PAGX
  // computed (PPT's font metrics differ slightly, so leaving wrapping to
  // PowerPoint produces visibly different break points).
  std::vector<Text*> mutableTexts;
  mutableTexts.reserve(runs.size());
  for (const auto& run : runs) {
    mutableTexts.push_back(const_cast<Text*>(run.text));
  }
  auto params = MakeTextBoxParams(box);
  auto textElements = TextLayout::MakeElements(mutableTexts);
  auto layoutResult = TextLayout::Layout(textElements, params, _layoutContext, !_ignoreGlyphRuns);

  // Editable export re-shapes Text::text to recover line and baseline metadata, but that fresh
  // layout is environment-dependent. In Web/WASM a missing typeface may fall back to the
  // character-count estimate (0.6 * fontSize per character), making an auto-sized centered frame
  // wider than the authored text and shifting every visible line. GlyphRun::bounds stores the
  // authoring layout's block bounds, so keep those dimensions for the PowerPoint envelope while
  // still using the fresh result above for line entries and editable runs.
  Rect embeddedBounds = {};
  bool allHaveEmbeddedGlyphRuns = true;
  std::vector<const Text*> embeddedTexts;
  embeddedTexts.reserve(runs.size());
  for (const auto& run : runs) {
    embeddedTexts.push_back(run.text);
    if (run.text->glyphRuns.empty()) {
      allHaveEmbeddedGlyphRuns = false;
    }
  }
  if (_ignoreGlyphRuns && allHaveEmbeddedGlyphRuns) {
    embeddedBounds = TextLayout::Layout(textElements, params, _layoutContext, true).bounds;
  }
  bool hasSingleEmbeddedLine =
      allHaveEmbeddedGlyphRuns && !isVertical && HasSingleEmbeddedHorizontalLine(embeddedTexts);
  float boxWidth = EffectiveTextBoxWidth(box);
  float boxHeight = EffectiveTextBoxHeight(box);
  bool hasBoxWidth = !std::isnan(boxWidth) && boxWidth > 0;
  float autoWidth = embeddedBounds.width > 0 ? embeddedBounds.width : layoutResult.bounds.width;
  float estWidth = hasBoxWidth ? boxWidth : autoWidth;
  if (estWidth <= 0) {
    estWidth = static_cast<float>(CountUTF8Characters(runs.front().text->text)) *
               runs.front().text->renderFontSize() * 0.6f;
  }
  float autoHeight = embeddedBounds.height > 0 ? embeddedBounds.height : layoutResult.bounds.height;
  float estHeight = (!std::isnan(boxHeight) && boxHeight > 0) ? boxHeight : autoHeight;
  if (estHeight <= 0) {
    estHeight = runs.front().text->renderFontSize() * 1.4f;
  }

  // Per-Text line metadata produced by PAGX's own layout. Use these line breaks as authoritative
  // paragraph boundaries (rather than letting PowerPoint re-wrap with its own font metrics, which
  // doesn't match the PAGX renderer) so the PPT output matches the PAGX rendering exactly. In
  // vertical mode each entry is a column instead of a row (baselineY stores -columnX so the
  // ascending sort below maps to right-to-left source order); columns dropped by
  // overflow="hidden" are absent from the layout result and therefore omitted from the PPT output
  // automatically. Embedded glyph runs only store bounds, so native PPT output reshapes their
  // editable Text attributes below to recover the missing byte-range metadata.
  std::vector<LineEntry> lineEntries;
  bool useLineLayout = true;
  TextLayoutResult editableTextResult;
  bool needsEditableTextLayout = false;
  for (size_t i = 0; i < runs.size(); ++i) {
    auto* mt = const_cast<Text*>(runs[i].text);
    auto* lines = layoutResult.getTextLines(mt);
    if (lines == nullptr) {
      needsEditableTextLayout = true;
      break;
    }
  }
  if (needsEditableTextLayout) {
    // See writeNativeText: all-embedded TextBox content has stored bounds but no byte-range line
    // metadata. Reshape once as a best-effort source of editable byte ranges; the embedded
    // positions below decide whether those ranges are authoritative enough to disable auto-wrap.
    editableTextResult = TextLayout::Layout(textElements, params, _layoutContext, false);
  }
  const TextLayoutResult* lineLayoutResult =
      needsEditableTextLayout ? &editableTextResult : &layoutResult;
  for (size_t i = 0; i < runs.size(); ++i) {
    auto* mt = const_cast<Text*>(runs[i].text);
    auto* lines = lineLayoutResult->getTextLines(mt);
    if (lines == nullptr) {
      useLineLayout = false;
      lineEntries.clear();
      break;
    }
    for (const auto& li : *lines) {
      if (li.byteStart >= li.byteEnd && !li.endsWithEllipsis) {
        continue;
      }
      lineEntries.push_back(
          {i, li.baselineY, li.byteStart, li.byteEnd, li.endsWithEllipsis, li.ellipsisUsesDots});
    }
  }
  if (useLineLayout && lineEntries.empty()) {
    useLineLayout = false;
  }

  if (hasSingleEmbeddedLine && useLineLayout) {
    std::vector<float> freshBaselines;
    for (const auto& entry : lineEntries) {
      AddDistinctLineCoordinate(&freshBaselines, entry.baselineY);
    }
    if (freshBaselines.size() != 1) {
      // The export host wrapped a source that the embedded authoring layout proves is one line.
      // Do not serialize those inferred breaks; emit the source runs continuously instead.
      useLineLayout = false;
      lineEntries.clear();
    }
  }
  bool disableAutoWrap = !box->wordWrap || hasSingleEmbeddedLine;

  emitTextBoxShapeFrame(out, box, transform, estWidth, estHeight, disableAutoWrap);

  // Paragraph base direction by UBA P2/P3. A TextBox carries a single pPr so
  // all runs share one base direction; concatenating the run text in source
  // order lets HasRTLParagraphBase walk until it hits the first strong
  // directional character, matching the paragraph-level rule that PAGX's ICU
  // BiDi uses. Vertical writing mode ignores rtl per OOXML, so we suppress it
  // in that case to avoid emitting a no-op attribute.
  bool rtl = false;
  if (!isVertical) {
    std::string combined;
    for (const auto& run : runs) {
      combined.append(run.text->text);
    }
    rtl = HasRTLParagraphBase(combined);
  }

  // OOXML defaults to algn="l" when the attribute is absent, so leave `algn`
  // null for the physical-Start case (whether logical-Start in LTR or
  // logical-End in RTL after the swap) and emit explicit "r" only for the
  // physical-End case.
  const char* algn = nullptr;
  switch (ResolveLogicalAlign(box->textAlign, rtl)) {
    case TextAlign::Center:
      algn = "ctr";
      break;
    case TextAlign::End:
      algn = "r";
      break;
    case TextAlign::Justify:
      algn = "just";
      break;
    case TextAlign::Start:
    default:
      break;
  }
  // PAGX lineHeight maps onto OOXML <a:lnSpc> in both writing modes (see writeNativeText for the
  // full rationale): horizontal lnSpc drives row pitch, eaVert lnSpc drives column pitch.
  int64_t lnSpcPts = LineHeightToSpcPts(box->lineHeight);

  // Build per-run styles up-front (font/size/bold/italic/color/typeface).
  // Alignment lives on a:pPr (not a:rPr) so we leave style.algn at nullptr here.
  std::vector<PPTRunStyle> runStyles;
  runStyles.reserve(runs.size());
  std::vector<bool> adjustEmojiRuns(runs.size(), false);
  // A run style cannot vary between lines, so only adjust an emoji run that contributes exactly
  // one laid-out line and has ordinary text on that same baseline. This avoids moving standalone
  // emoji lines merely because an unrelated line elsewhere in the TextBox contains normal text.
  if (_ignoreGlyphRuns && !isVertical && useLineLayout) {
    constexpr float baselineEpsilon = 0.5f;
    std::vector<bool> emojiRuns(runs.size(), false);
    for (size_t i = 0; i < runs.size(); ++i) {
      emojiRuns[i] = HasOnlyEmbeddedEmojiGlyphs(runs[i].text);
    }
    for (size_t runIndex = 0; runIndex < runs.size(); ++runIndex) {
      if (!emojiRuns[runIndex]) {
        continue;
      }
      const LineEntry* emojiLine = nullptr;
      bool hasMultipleLines = false;
      for (const auto& line : lineEntries) {
        if (line.runIndex != runIndex) {
          continue;
        }
        if (emojiLine != nullptr) {
          hasMultipleLines = true;
          break;
        }
        emojiLine = &line;
      }
      if (emojiLine == nullptr || hasMultipleLines) {
        continue;
      }
      for (const auto& siblingLine : lineEntries) {
        if (!emojiRuns[siblingLine.runIndex] &&
            std::fabs(siblingLine.baselineY - emojiLine->baselineY) < baselineEpsilon) {
          adjustEmojiRuns[runIndex] = true;
          break;
        }
      }
    }
  }
  // DrawingML exposes run-level vertical positioning only through baseline, which PowerPoint
  // renders as subscript and therefore at 60% of the declared font size. Increase the declared
  // size by the inverse factor so the visible emoji retains the authored size while a small
  // negative baseline optically aligns it with adjacent text.
  constexpr int emojiBaseline = -10000;
  constexpr double powerPointSubscriptScale = 0.6;
  for (size_t i = 0; i < runs.size(); ++i) {
    const auto& run = runs[i];
    auto style = BuildRunStyle(run.text, run.fill, run.stroke, alpha);
    if (adjustEmojiRuns[i]) {
      style.baseline = emojiBaseline;
      style.fontSize = static_cast<int>(
          std::lround(static_cast<double>(style.fontSize) / powerPointSubscriptScale));
    }
    runStyles.push_back(std::move(style));
  }

  // Locate the first run whose text contains a `\t` and use its renderFontSize
  // to set the paragraph's defTabSz. PAGX shapes each Text with its own
  // `4 * fontSize` tab stop; OOXML can carry only a single defTabSz per
  // paragraph, so mixed-size rich text with tabs in multiple runs may still
  // drift slightly — but matching the first tab-bearing run keeps the common
  // single-style case exact. Skip the override entirely when no run has a
  // tab so the master's default value still applies (no XML noise).
  int64_t defTabSzEMU = 0;
  for (const auto& run : runs) {
    if (run.text->text.find('\t') != std::string::npos) {
      defTabSzEMU = PagxTabSizeEMU(run.text->renderFontSize());
      break;
    }
  }

  ParagraphEmitter emitter{this, out, algn, lnSpcPts, rtl, defTabSzEMU};
  emitTextBoxBody(runs, runStyles, lineEntries, useLineLayout, emitter);

  out.closeElement();  // p:txBody
  out.closeElement();  // p:sp
}

// ── Element / layer traversal ──────────────────────────────────────────────
//
// PAGX's vector-element model is "accumulate-render": each Layer maintains an
// implicit geometry list that grows as Rectangle / Ellipse / Path / Text
// elements are encountered in document order. A Painter (Fill or Stroke)
// renders every geometry currently in scope; geometry stays in the list, so
// subsequent painters can render it again (multi-fill / multi-stroke).
//
// Group is a *one-way* scope:
//   * Painters declared inside a Group only see geometry added inside that
//     same Group (the scope_start index in `processVectorScope` enforces this).
//   * Geometry added inside a Group propagates upward when the Group exits, so
//     painters at the outer scope can still render that geometry — this is how
//     `<Group><Rect/></Group><Fill/>` ends up filling the rect (the
//     "Propagation" case in samples/group.pagx).
//
// PowerPoint shapes only carry a single fill + single stroke, so each painter
// emits its own copy of every visible geometry (`emitGeometryWithFs`); shapes
// rendered later overlap earlier ones, matching PAGX's "later painter renders
// on top" rule. This is also what makes the multi-fill / multi-stroke samples
// render correctly.
//
// Layer is the accumulation boundary — geometry never crosses a Layer boundary,
// so the accumulator is created fresh per `writeElements` call.

}  // namespace pagx
