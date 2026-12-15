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
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>
#include "pagx/PAGXDocument.h"

namespace pagx {

class FontConfig;
class Data;

/**
 * Export options for PPTExporter. The struct is extensible by appending fields; `structSize`
 * bounds the layout that the exporter may read.
 */
struct PPTExportOptions {
  static constexpr uint32_t CURRENT_VERSION = 1;

  /**
   * Size of the options layout supplied by the caller. Use default initialization (`{}` or default
   * construction) so this field is populated with `sizeof(PPTExportOptions)`. A zero value means no
   * fields are readable and every option falls back to its default; do not use `{0}` or `memset`
   * and then assign fields without restoring `structSize`. Only override it when constructing a
   * compatibility wrapper with an older, smaller layout.
   */
  uint32_t structSize = sizeof(PPTExportOptions);

  /**
   * Reserved for future semantic compatibility checks. The exporter currently ignores this field;
   * `structSize` alone determines which option fields are readable.
   */
  uint32_t version = CURRENT_VERSION;

  /**
   * Whether to convert text elements to path geometry using pre-shaped glyph outlines. When
   * enabled, text with GlyphRun data is rendered as custom geometry paths instead of native PPTX
   * text runs, ensuring identical rendering across platforms without font dependency. Falls back to
   * native text when glyph outline data is unavailable. The default value is false.
   */
  bool convertTextToPath = false;

  /**
   * Whether to ignore the GlyphRun elements carried by a Text node and always render it as native
   * PPTX text runs derived from the Text's `text` attribute. When a Text carries GlyphRun data the
   * exporter normally treats those pre-shaped glyphs as the authoritative geometry and emits them
   * as custom paths, because native a:r runs cannot express arbitrary glyph IDs / per-glyph offsets
   * / anchors / rotations. Enabling this flag discards the GlyphRun geometry and falls back to
   * native, editable PowerPoint text instead, at the cost of exact glyph-level fidelity. Text nodes
   * that have no GlyphRun data are unaffected. This is the direct opposite of convertTextToPath, so
   * setting both leaves convertTextToPath in effect and this flag is ignored. The default value is
   * false.
   */
  bool ignoreGlyphRuns = false;

  /**
   * Whether to bridge nested contours within a single path element. When enabled, contours that
   * contain inner holes are connected by bridge edges so the hole is expressed as a single
   * self-intersecting sub-path, which some renderers require for correct even-odd fill. When
   * disabled, each contour is emitted as a separate sub-path inside the path list. The default
   * value is false.
   */
  bool bridgeContours = false;

  /**
   * Whether to resolve path-modifier elements (TrimPath, RoundCorner, MergePath, Polystar) into
   * editable custom geometry by applying the modifier through tgfx::Path operations and emitting
   * the resulting path as a:custGeom. When disabled, modifiers are dropped on the floor (matching
   * V1 behavior). When enabled, the modifier itself is no longer live but the resulting shape
   * remains a fully editable PPT shape. The default value is true.
   */
  bool resolveModifiers = true;

  /**
   * Whether to bake layers that use features OOXML cannot represent natively — masks, scrollRect
   * clipping, blend modes outside of Normal/Multiply/Screen/Darken/Lighten, and wide-gamut color
   * sources (DisplayP3, etc.) — into PNG patches. When true, the layer is rendered to a PNG patch
   * so the visual result matches the tgfx renderer; for unsupported blend modes the backdrop
   * beneath the layer is baked into the patch as well, turning any native content under it into
   * pixels so the blend composites correctly. When false, these features are silently dropped
   * and the layer is emitted as editable vector shapes (the mask effect is ignored, the
   * scrollRect is dropped, the blend mode falls back to Normal, and wide-gamut colors are
   * clamped to sRGB), preserving full editability at the cost of visual fidelity. Tiled image
   * patterns are always baked regardless of this flag because the native OOXML a:tile mechanism
   * produces inconsistent scaling across PowerPoint and Keynote. Features with no meaningful
   * vector fallback (TextPath, TextModifier, ColorMatrix, TextureFilter, conic/diamond gradients,
   * shear transforms) are always baked regardless of this flag. The default value is true,
   * favouring visual fidelity over editability — callers that need editable vector output for
   * unsupported features should set this to false explicitly.
   */
  bool bakeUnsupported = true;

  /**
   * Oversampling factor applied when a layer has to be baked to PNG. The Surface behind every bake
   * (masked layer, scrollRect fallback, blend/wide-gamut fallback, tiled pattern) is sized at
   * `ceil(logicalSize * rasterScale)` physical pixels, while the placed picture keeps the logical
   * EMU dimensions — the consumer stretches the denser bitmap over the same visible area, giving
   * a crisper result at the cost of file size.
   *
   * Valid range: (0, 4]. Values outside this range are clamped at the entry point — passing 0 or
   * a negative value would otherwise silently produce a zero-pixel surface. The default is 2.0
   * (i.e. @2x assets), matching the default of HTMLExportOptions::rasterScale.
   */
  float rasterScale = 2.0f;

  /**
   * Optional FontConfig for text layout. When provided, registered and fallback fonts from the
   * FontConfig are used for text shaping and measurement, producing accurate text bounding boxes.
   * When nullptr, the exporter falls back to system fonts via platform-native font lookup.
   */
  FontConfig* fontConfig = nullptr;
};

static_assert(std::is_standard_layout<PPTExportOptions>::value,
              "PPTExportOptions must remain standard-layout.");
static_assert(offsetof(PPTExportOptions, structSize) == 0,
              "PPTExportOptions::structSize must remain the first field.");

/**
 * PPTExporter converts one or more PAGXDocuments into PPTX (PowerPoint) format. Each PAGXDocument
 * becomes one slide, in the order supplied; all layers of a document are placed in its slide. The
 * presentation slide size is taken from the first document — PPTX stores a single slide size for
 * the whole deck. Later documents keep their native coordinates; content outside the first
 * document's canvas is clipped rather than scaled. A structurally valid document with no visible
 * content intentionally produces a blank slide.
 * GPU locking: callers must not hold the same GPU device's context lock while calling export
 * methods. The exporter acquires and releases device locks internally when rasterizing assets.
 */
class PPTExporter {
 public:
  using Options = PPTExportOptions;

  /**
   * Exports a sequence of PAGXDocuments to a multi-slide PPTX file at the specified path. Each
   * document produces one slide in the order given; a single-element list yields a one-slide deck.
   * @param documents the PAGXDocuments to export, one slide per entry. Pointers are non-const
   *        because internal layout computation may cache intermediate results. Must not be empty
   *        or contain nullptr entries or unresolved imports.
   * @param filePath the output file path. The file will be created or overwritten.
   * @param options export options controlling text rendering and mask handling.
   * @return true if the PPTX file was written successfully, false if the document list was
   *         invalid, layout reported an error, the file could not be created, or a write error
   *         occurred.
   */
  static bool ToFile(const std::vector<PAGXDocument*>& documents, const std::string& filePath,
                     const Options& options = {});

  /**
   * Exports a sequence of PAGXDocuments to an in-memory multi-slide PPTX buffer without writing to
   * disk. This lets the caller decide what to do with the bytes — persist them to a file, upload
   * them over the network, hand them to another library, etc. Each document produces one slide in
   * the order given; a single-element list yields a one-slide deck.
   * @param documents the PAGXDocuments to export, one slide per entry. Pointers are non-const
   *        because internal layout computation may cache intermediate results. Must not be empty
   *        or contain nullptr entries or unresolved imports.
   * @param options export options controlling text rendering and mask handling.
   * @param errorMsg optional pointer to receive a human-readable error description on failure.
   * @return a Data object holding the complete PPTX (OOXML .zip) payload, or nullptr if the
   *         document list was invalid, layout reported an error, or the documents could not be
   *         serialized.
   */
  static std::shared_ptr<Data> ToData(const std::vector<PAGXDocument*>& documents,
                                      const Options& options = {}, std::string* errorMsg = nullptr);
};

}  // namespace pagx
