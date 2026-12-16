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
//  License is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/types/LayerPlacement.h"
#include "pagx/types/Matrix.h"
#include "pagx/utils/CSSFontStyle.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "tgfx/layers/VectorDraw.h"

namespace pagx {

class ColorSource;
class Element;
class Gradient;
class ModifierResolver;
class SVGAnimationWriter;
class SVGExportSession;
class Text;
class GPUContext;
class Node;
class Repeater;
class XMLBuilder;
struct SVGFrameSnapshot;
struct SVGInstanceLayerSnapshot;
struct SVGPreparedCompiledRecord;
struct SVGGroupTransformStep;
struct SVGTransformTrackPlan;
struct SVGSampledDataTrack;
struct TextGlyphParams;

/** True when `value` is a legal XML Name that can be emitted as an SVG id. */
bool IsValidSVGId(const std::string& value);

/** Maps an authored id to a legal XML Name; legal names pass through unchanged. */
std::string NormalizeSVGId(const std::string& value);

/** Identifies one actual output leaf without collapsing glyph runs or repeated geometry copies. */
struct SVGPreparedLeaf {
  std::string id = {};
  size_t drawOrdinal = 0;
  size_t geometryOrdinal = 0;
  size_t runOrdinal = 0;
  size_t paintOrdinal = 0;
  size_t glyphOrdinal = 0;
  tgfx::VectorPaintSnapshot::Role role = tgfx::VectorPaintSnapshot::Role::Base;
  const void* sourceTag = nullptr;
  const void* painterTag = nullptr;
  const void* sourceEndpoint = nullptr;
  const void* painterEndpoint = nullptr;
};

/**
 * Stable cross-frame identity for attaching a sampled track to one prepared leaf. The run ordinal
 * is excluded on purpose: the source prepare may split one geometry into a different number of
 * glyph runs per frame, while the geometry ordinal and the text-global glyph ordinal stay fixed.
 */
struct SVGPreparedLeafKey {
  const void* sourceTag = nullptr;
  const void* painterTag = nullptr;
  size_t geometryOrdinal = 0;
  size_t paintOrdinal = 0;
  size_t glyphOrdinal = 0;
  tgfx::VectorPaintSnapshot::Role role = tgfx::VectorPaintSnapshot::Role::Base;
  std::string renderIdentity = {};

  bool operator==(const SVGPreparedLeafKey& other) const {
    if (!renderIdentity.empty() || !other.renderIdentity.empty()) {
      return renderIdentity == other.renderIdentity && paintOrdinal == other.paintOrdinal &&
             role == other.role;
    }
    return sourceTag == other.sourceTag && painterTag == other.painterTag &&
           geometryOrdinal == other.geometryOrdinal && paintOrdinal == other.paintOrdinal &&
           glyphOrdinal == other.glyphOrdinal && role == other.role;
  }
};

struct SVGPreparedLeafKeyHash {
  size_t operator()(const SVGPreparedLeafKey& key) const noexcept {
    size_t hash = 0;
    if (key.renderIdentity.empty()) {
      hash = std::hash<const void*>{}(key.sourceTag);
      hash ^= std::hash<const void*>{}(key.painterTag) << 1;
      hash ^= std::hash<size_t>{}(key.geometryOrdinal) << 3;
      hash ^= std::hash<size_t>{}(key.glyphOrdinal) << 7;
    } else {
      hash = std::hash<std::string>{}(key.renderIdentity);
    }
    hash ^= std::hash<size_t>{}(key.paintOrdinal) << 5;
    hash ^= static_cast<size_t>(key.role) << 9;
    return hash;
  }
};

/** Tracks glyph ranges independently for each actual painter consuming a source geometry. */
using SVGPreparedGlyphCursors =
    std::unordered_map<SVGPreparedLeafKey, size_t, SVGPreparedLeafKeyHash>;

/** SMIL timing shared by every sampled leaf track, taken from the source animation clock. */
struct SVGLeafTiming {
  double durationSeconds = 0;
  std::string begin = {};
  bool repeatIndefinite = false;
  bool mirror = false;
  bool paused = false;
};

/** A sampled per-leaf opacity track; values are the absolute scope / painter / glyph alpha. */
struct SVGPreparedLeafOpacityTrack {
  std::vector<double> keyTimes = {};
  std::vector<double> values = {};
  SVGLeafTiming timing = {};
};

/** A sampled per-glyph placement track; matrices are absolute geometry-to-layer transforms. */
struct SVGPreparedLeafTransformTrack {
  std::vector<double> keyTimes = {};
  std::vector<tgfx::Matrix> matrices = {};
  SVGLeafTiming timing = {};
  /** Emits component-wise matrix interpolation instead of the decomposed transform parts. */
  bool matrixValues = false;
};

/** A sampled per-paint color, alpha and stroke-width track for solid glyph paints. */
struct SVGPreparedLeafPaintTrack {
  std::vector<double> keyTimes = {};
  std::vector<std::string> colors = {};
  std::vector<double> alphas = {};
  std::vector<double> strokeWidths = {};
  bool stroke = false;
  bool hasColor = false;
  bool hasAlpha = false;
  bool hasWidth = false;
  SVGLeafTiming timing = {};
};

/** Three-state result of one prepared draw emission; ValidEmpty is not a failure. */
enum class SVGPreparedEmitResult { Output, ValidEmpty, Failed };

/** Emits only frozen prepared geometry and paints; authored endpoint pointers remain identities. */
/** Placement metadata carried from the authored TextBox into prepared text emission. */
struct SVGPreparedTextScope {
  tgfx::Point offset = {};
  bool vertical = false;
};

/** Real face weight and slant parsed from a PAGX `fontStyle` label; synthetic emphasis is separate. */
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

class SVGPreparedEmitter {
 public:
  /** Shares definitions, actors, raster context, and quota across every actual export leaf. */
  SVGPreparedEmitter(XMLBuilder* defs, const SVGExportOptions& options,
                     std::shared_ptr<SVGExportBudget> budget, const SVGFrameSnapshot* frame,
                     GPUContext* gpu, SVGExportSession* session,
                     std::vector<std::string>* warnings);

  /** Keeps source-free emitter construction available to focused emission tests. */
  SVGPreparedEmitter(XMLBuilder* defs, const SVGExportOptions& options,
                     std::shared_ptr<SVGExportBudget> budget, const SVGFrameSnapshot* frame,
                     GPUContext* gpu, std::vector<std::string>* warnings)
      : SVGPreparedEmitter(defs, options, budget, frame, gpu, nullptr, warnings) {
  }

  /** Emits matching paints in their original order; valid empty output succeeds without a leaf. */
  SVGPreparedEmitResult EmitDraw(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                 float layerAlphaMultiplier, LayerPlacement placement,
                                 size_t glyphOrdinal = std::numeric_limits<size_t>::max());

  /**
   * Emits one batch of consecutive static Fidelity text draws as a single compound path. Returns
   * handled=false without consuming budgets or writing output when the batch cannot be merged
   * equivalently, so the caller can replay every op through EmitDraw.
   */
  SVGPreparedEmitResult emitAggregatedTextOutlines(
      XMLBuilder& out, const std::vector<const tgfx::VectorDrawOp*>& ops,
      float layerAlphaMultiplier, LayerPlacement placement, bool* handled);

  /** True when two text draws share the paint state required to join one compound path. */
  bool sameAggregatedTextOutlinePaint(const tgfx::VectorDrawOp& first,
                                      const tgfx::VectorDrawOp& second) const;

  /**
   * Emits a same-source Fill text draw and Stroke draw as one <text> per physical line. Returns
   * handled=false without writing output or consuming budgets when the pair cannot be merged, so
   * the caller can emit both draws independently.
   */
  SVGPreparedEmitResult EmitCombinedNativeText(XMLBuilder& out, const tgfx::VectorDrawOp& fillOp,
                                               const tgfx::VectorDrawOp& strokeOp,
                                               float layerAlphaMultiplier, LayerPlacement placement,
                                               bool* handled);

  /** Emits an owned prototype with its proved geometry, paint, clock and stable source identity. */
  SVGPreparedEmitResult emitCompiledDraw(XMLBuilder& out, const SVGPreparedCompiledRecord& record,
                                         float layerAlphaMultiplier, LayerPlacement placement);

  /** Bool compatibility wrapper for existing callers; Failed is the only false value. */
  bool Emit(XMLBuilder& out, const tgfx::VectorDrawOp& op, float layerAlphaMultiplier,
            LayerPlacement placement) {
    return EmitDraw(out, op, layerAlphaMultiplier, placement) != SVGPreparedEmitResult::Failed;
  }

  /** Selects the actual instance for font identity matching and structured diagnostics. */
  void setInstancePath(const std::string& path) {
    instancePath = path;
  }

  /** Selects the actual layer copy used to correlate output with an independent source witness. */
  void setLayerPath(const std::string& path) {
    layerPath = path;
  }

  /** Selects source contour coverage without applying effect colors or painter alpha. */
  void setContourMode(bool value) {
    contourMode = value;
  }

  /** Writes clip-rule on geometry emitted into a <clipPath> body. */
  void setClipPathContent(bool value) {
    clipPathContent = value;
  }

  /** Supplies finite visible paint coverage without changing fitting bounds or native path topology. */
  void setCoverageBounds(const tgfx::Rect& bounds) {
    coverageBounds = bounds;
  }

  /** Reuses the caller's generated fonts; only actual actor-to-author typeface matches are used. */
  void setWoff2Fonts(const std::unordered_map<const Font*, Woff2FontResult>* fonts) {
    woff2Fonts = fonts;
  }

  /** Placement metadata for a Text whose modifier-only TextBox is not part of prepared glyphs. */
  void setTextOffsets(const std::unordered_map<const Text*, SVGPreparedTextScope>* offsets) {
    textOffsets = offsets;
  }

  /** Transform folded into every emitted leaf when the caller opens no wrapping <g>. */
  void setBaseTransform(const Matrix& matrix);

  /** Layer id carried by the single element emitted when the caller opens no wrapping <g>. */
  void setFoldedLayerId(const std::string& id) {
    foldedLayerId = NormalizeSVGId(id);
  }

  /** Selects the frame that provides actual actor/font identities for this emission. */
  void setFrame(const SVGFrameSnapshot* value) {
    frame = value;
  }

  /** Attaches sampled per-leaf opacity tracks to matching prepared glyph leaves. */
  void setLeafOpacityTracks(
      const std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafOpacityTrack,
                               SVGPreparedLeafKeyHash>* tracks) {
    leafOpacityTracks = tracks;
  }

  /** Returns the per-glyph placement matrix used by the prepared glyph output. */
  static tgfx::Matrix GlyphMatrix(const tgfx::GlyphRun& run, size_t index);

  /** Returns the text-global first glyph ordinal of `op` and advances the geometry cursor. */
  static size_t TakeGlyphOrdinal(const tgfx::VectorDrawOp& op, SVGPreparedGlyphCursors* cursors);

  /** Identifies a paint branch independently of the presence of its base or overlay sibling. */
  static SVGPreparedLeafKey LeafKey(const tgfx::VectorDrawOp& op, size_t glyphIndex,
                                    tgfx::VectorPaintSnapshot::Role role,
                                    const SVGInstanceLayerSnapshot* layer);

  /** Attaches sampled per-glyph placement tracks to matching prepared glyph leaves. */
  void setLeafTransformTracks(
      const std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafTransformTrack,
                               SVGPreparedLeafKeyHash>* tracks) {
    leafTransformTracks = tracks;
  }

  /** Attaches sampled solid paint tracks to matching prepared glyph leaves. */
  void setLeafPaintTracks(const std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafPaintTrack,
                                                   SVGPreparedLeafKeyHash>* tracks) {
    leafPaintTracks = tracks;
  }

  /** Formats one prepared solid color as an SVG color string. */
  static std::string ColorString(const tgfx::Color& color);

  /** Restricts tag dereferencing to nodes the caller proves are authored endpoints. */
  void setAuthoredSources(const std::unordered_set<const Node*>* sources) {
    authoredSources = sources;
  }

  /**
   * Shares the writer that owns native per-channel SMIL. A prepared primitive element is the single
   * host for both its frozen attributes and the tracks compiled for the authored source, so width,
   * height, radius and corner channels animate on the same element the static path emits.
   */
  void setShapeAnimations(SVGAnimationWriter* writer) {
    shapeAnimations = writer;
  }

  /** Decorates every prepared leaf with one animated container pose in prepared coordinates. */
  void setGroupTransformSteps(const std::vector<SVGGroupTransformStep>* steps) {
    groupTransformSteps = steps;
  }

  /** Shares the export-owned modifier resolver for sampled shape fallbacks. */
  void setModifierResolver(ModifierResolver* resolver) {
    modifierResolver = resolver;
  }

  /**
   * Keeps a rectangle or ellipse element for a non-centered stroke instead of its band contour.
   * Static output keeps the exact band contract; only a layer whose channels animate on the
   * primitive needs the element so width / radius tracks have a host.
   */
  void setAlignmentPrimitiveHost(bool value) {
    alignmentPrimitiveHost = value;
  }

  /** Disables primitive elements for sources whose paints must stay one element per painter. */
  void setPrimitiveExclusions(const std::unordered_set<const void*>* sources) {
    primitiveExclusions = sources;
  }

  /** Shares the document's reserved and emitted ids so generated defs never shadow authored ones. */
  void setIdPools(const std::unordered_set<std::string>* reserved,
                  std::unordered_set<std::string>* used) {
    reservedIds = reserved;
    usedIds = used;
  }

  /** Restarts the per-layer glyph ordinals so each emission pass numbers glyphs from zero. */
  void resetGlyphCursors() {
    glyphCursors.clear();
  }

  /** Returns output identities from the most recent call for instance-scoped track attachment. */
  const std::vector<SVGPreparedLeaf>& emittedLeaves() const {
    return leaves;
  }

  /** Reports the first local, shared allocation, or definitions failure without permitting fallback. */
  bool failed() const;

  /** Distinguishes an empty successful draw from any latched failure. */
  bool validEmpty() const {
    return empty && !failed();
  }

 private:
  static constexpr size_t MAX_PATH_SEGMENT_BYTES = 400;

  struct Geometry {
    tgfx::Path path = {};
    tgfx::Path coverage = {};
    tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
    std::shared_ptr<tgfx::TextBlob> bitmapCoverage = nullptr;
    tgfx::Path alignmentClip = {};
    bool svgStroke = false;
    // Hairline expansion can preserve its input path, which must never become a filled region.
    bool unexpandedStroke = false;
    bool needsAlignmentClip = false;
  };

  struct PaintValue {
    std::string value = {};
    std::string p3Value = {};
    float alpha = 1;
    bool bake = false;
    bool empty = false;
  };

  struct ImageEntry {
    std::shared_ptr<tgfx::Image> image = nullptr;
    ResourceResult resource = {};
    std::string uri = {};
  };

  struct GlyphImageEntry {
    // Color glyph resources do not change when only synthetic bold differs.
    tgfx::Font font = {};
    tgfx::GlyphID glyph = 0;
    tgfx::Stroke stroke = {};
    bool stroked = false;
    tgfx::Matrix matrix = tgfx::Matrix::I();
    std::shared_ptr<tgfx::Image> image = nullptr;
    std::shared_ptr<tgfx::ImageCodec> codec = nullptr;
  };

  struct TextRunSpan {
    const Woff2FontResult* font = nullptr;
    size_t blobRunIndex = 0;
    std::string text = {};
    std::vector<size_t> glyphIndices = {};
    std::vector<float> glyphX = {};
    std::vector<float> glyphY = {};
    float fontSize = 0;
    bool fauxBold = false;
    bool fauxItalic = false;
  };

  static bool FiniteMatrix(const tgfx::Matrix& matrix);
  static bool FiniteRect(const tgfx::Rect& bounds);
  static bool FiniteColor(const tgfx::Color& color);
  static std::string MatrixString(const tgfx::Matrix& matrix);
  static const char* BlendString(tgfx::BlendMode mode);
  static bool HasNativeSampling(const tgfx::VectorColorSnapshot& source);

  bool report(const std::string& code, const std::string& message, bool fatal,
              const std::string& outputClass = "none");
  /** Reports one paint-level loss that BestEffort keeps exporting without. */
  void reportDropped(const std::string& code, const std::string& message, const Node* source);
  void addWarning(std::string message, const char* reasonCode, SVGDiagnosticAction action,
                  const Node* source);
  bool open(XMLBuilder& out, const char* tag);
  bool checkOutput(const XMLBuilder& out);
  bool serialize(const tgfx::Path& path, std::string* result);
  bool prepareGeometry(const tgfx::Path& original, const tgfx::LayerPaint& paint,
                       Geometry* geometry);
  bool preparePaint(const tgfx::VectorPaintSnapshot& snapshot, const Geometry& geometry,
                    PaintValue* value, bool excludeGlyphAlpha = false);
  bool emitStops(const tgfx::VectorColorSnapshot& source, const Gradient* gradient);
  /** Returns the authored gradient behind the current painter, if any. */
  const Gradient* authoredGradient() const;
  /** True when an authored gradient or stop track decorates the current prepared paint. */
  bool hasGradientAnimates() const;
  /** Writes gradient endpoint tracks on the def element just opened. */
  bool writeGradientAnimates(const Gradient* gradient);
  bool emitPattern(const tgfx::VectorPaintSnapshot& snapshot, const Geometry& geometry,
                   PaintValue* value);
  bool checkImageLimits(int width, int height, ImageResourceLimits* limits);
  bool reserveImage(int width, int height, ImageResourceLimits* limits);
  ImageEntry* imageResource(const std::shared_ptr<tgfx::Image>& image,
                            const tgfx::ImageCodec* glyphCodec);
  const Image* sourceImage(const std::shared_ptr<tgfx::Image>& image) const;
  /** Returns the authored Image behind the current painter's ImagePattern when it carries bytes. */
  const Image* authoredPatternImage() const;
  /** Matches a runtime image against every actor's authored Image node, preferring this instance. */
  const Image* instanceImage(const std::shared_ptr<tgfx::Image>& image) const;
  bool emitAlignmentClip(const Geometry& geometry, std::string* id, bool* isMask);
  bool emitAlignmentShape(XMLBuilder& out, const Geometry& geometry, const char* fill);
  const Element* authoredElement(const void* tag) const;
  const Text* authoredText(const void* tag) const;
  bool effectiveText(const tgfx::VectorDrawOp& op, TextGlyphParams* state) const;
  const SVGInstanceLayerSnapshot* currentLayer() const;
  /** True when the authored painter of this draw carries a paint channel track. */
  bool hasPainterAnimates(bool stroked) const;
  /** Writes the authored painter tracks that decorate the element just opened. */
  bool writePainterAnimates(XMLBuilder& out, bool stroked, float alpha);
  /** Returns the authored Repeater that produced this draw's copy lineage, if any. */
  const Repeater* copyRepeater(const tgfx::VectorDrawOp& op) const;
  /** True when the draw belongs to a Repeater whose `copies` channel animates. */
  bool hasCopyAlphaAnimates(const tgfx::VectorDrawOp& op) const;
  /** Emits the discrete per-copy opacity steps on the element just opened. */
  bool writeCopyAlphaAnimates(XMLBuilder& out, const tgfx::VectorDrawOp& op, bool stroked,
                              float alpha);
  /** True when the authored source drives a `d` track on this prepared path host. */
  bool hasDataAnimates(const Element* source) const;
  /** Writes the authored `d` track on the prepared path element just opened. */
  bool writeDataAnimates(XMLBuilder& out, const Element* source);
  /** True when source geometry must be re-baked through a Trim/Round/Merge chain. */
  bool needsModifierRebake(const Element* source) const;
  /** Samples final prepared shapes into one certified `d` track for the current leaf. */
  bool hasBakedDataAnimates(const Element* source, SVGSampledDataTrack* track) const;
  bool KeepsDashPattern() const;
  bool emitPrimitive(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                     size_t glyphIndex, const Geometry& geometry, const PaintValue& value,
                     float alpha, const tgfx::Matrix& placement, bool* emitted);
  bool emitPath(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex, size_t glyphIndex,
                const Geometry& geometry, const PaintValue& value, float alpha,
                const tgfx::Matrix& placement);
  bool emitSingularLeaf(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                        size_t glyphIndex, const Geometry& geometry, const PaintValue& value,
                        float alpha, const tgfx::Matrix& placement);
  bool emitBake(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex, size_t glyphIndex,
                const Geometry& geometry, float alpha);
  bool emitGlyphs(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                  size_t glyphIndex, float alpha);
  bool canAggregateTextOutline(const tgfx::VectorDrawOp& op, size_t paintIndex, size_t glyphIndex,
                               float alpha) const;
  bool canEmitTextRun(const tgfx::VectorDrawOp& op, size_t paintIndex, size_t glyphIndex,
                      const tgfx::GlyphRun& run) const;
  bool buildTextRunSpans(const tgfx::TextBlob& blob, const std::string& text,
                         std::vector<TextRunSpan>* spans) const;
  bool emitTextHost(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                    size_t glyphIndex, float alpha, bool* emitted);
  bool canEmitNativeText(const tgfx::VectorDrawOp& op, size_t paintIndex, size_t glyphIndex,
                         const tgfx::GlyphRun& run) const;
  bool emitNativeText(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                      size_t glyphIndex, const tgfx::GlyphRun& run, const Geometry& geometry,
                      const PaintValue& value, float alpha);
  bool emitTextRun(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                   size_t glyphIndex, size_t blobRunIndex, const tgfx::GlyphRun& run,
                   const Geometry& geometry, const PaintValue& value, float alpha, bool* emitted);
  bool emitBitmapGlyph(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                       size_t glyphIndex, const tgfx::GlyphRun& run, size_t runIndex,
                       const tgfx::Matrix& matrix, float alpha);
  bool emitWoff2Glyph(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                      size_t glyphIndex, const tgfx::GlyphRun& run, size_t runIndex,
                      const tgfx::Matrix& matrix, const Geometry& geometry, const PaintValue& value,
                      float alpha, const tgfx::Matrix& placement, bool allowText);
  const Font* authorFont(const tgfx::Font& font) const;
  const Woff2FontResult* matchedFont(const tgfx::Font& font, tgfx::GlyphID glyph) const;
  void leafAttributes(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                      size_t glyphIndex, const tgfx::Matrix& matrix, bool transformFirst = false);
  bool attachLeafAnimations(XMLBuilder& out, const SVGPreparedLeafKey& key,
                            const char* textContent = nullptr);
  bool emitCompiledTracks(XMLBuilder& out, const std::string& targetId);
  bool emitTransformAnimates(XMLBuilder& out, const SVGPreparedLeafTransformTrack& track);
  bool prepareLeafGroupTransformHosts(XMLBuilder& out, const tgfx::Matrix& placement,
                                      SVGTransformTrackPlan* plan,
                                      std::vector<std::string>* hostIds, bool* hosted);
  void paintAttributes(XMLBuilder& out, const tgfx::LayerPaint& paint, const PaintValue& value,
                       bool stroke, float alpha);
  static void appendP3Style(std::string& style, const char* property, const PaintValue& value,
                            float alpha);
  void writeStrokeStyleAttributes(XMLBuilder& out, const tgfx::LayerPaint& paint);
  void combinedPaintAttributes(XMLBuilder& out, const tgfx::LayerPaint& fillPaint,
                               const PaintValue& fillValue, const tgfx::LayerPaint& strokePaint,
                               const PaintValue& strokeValue, float fillAlpha, float strokeAlpha);
  std::string nextDefinition(const char* prefix);

  XMLBuilder* defs = nullptr;
  SVGExportOptions options = {};
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  const SVGFrameSnapshot* frame = nullptr;
  GPUContext* gpu = nullptr;
  SVGExportSession* session = nullptr;
  std::vector<std::string>* warnings = nullptr;
  const std::unordered_map<const Font*, Woff2FontResult>* woff2Fonts = nullptr;
  const std::unordered_map<const Text*, SVGPreparedTextScope>* textOffsets = nullptr;
  tgfx::Matrix baseTransform = {};
  std::string foldedLayerId = {};
  const std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafOpacityTrack, SVGPreparedLeafKeyHash>*
      leafOpacityTracks = nullptr;
  const std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafTransformTrack,
                           SVGPreparedLeafKeyHash>* leafTransformTracks = nullptr;
  const std::unordered_map<SVGPreparedLeafKey, SVGPreparedLeafPaintTrack, SVGPreparedLeafKeyHash>*
      leafPaintTracks = nullptr;
  SVGPreparedLeafKey lastLeafKey = {};
  SVGPreparedGlyphCursors glyphCursors = {};
  const std::unordered_set<const Node*>* authoredSources = nullptr;
  SVGAnimationWriter* shapeAnimations = nullptr;
  const std::vector<SVGGroupTransformStep>* groupTransformSteps = nullptr;
  ModifierResolver* modifierResolver = nullptr;
  bool alignmentPrimitiveHost = false;
  const std::unordered_set<const void*>* primitiveExclusions = nullptr;
  const std::unordered_set<std::string>* reservedIds = nullptr;
  std::unordered_set<std::string>* usedIds = nullptr;
  const Element* currentPainter = nullptr;
  const void* currentSourceTag = nullptr;
  bool currentSourceIsRectangle = false;
  bool currentSourceIsEllipse = false;
  std::string instancePath = "root";
  std::unordered_set<const void*> nativeFallbackTexts = {};
  std::unordered_map<const void*, std::unordered_set<size_t>> nativeEmittedLines = {};
  std::string layerPath = {};
  tgfx::Rect coverageBounds = tgfx::Rect::MakeEmpty();
  std::vector<SVGPreparedLeaf> leaves = {};
  std::vector<ImageEntry> images = {};
  std::vector<GlyphImageEntry> glyphImages = {};
  size_t leafOrdinal = 0;
  size_t definitionOrdinal = 0;
  bool failure = false;
  bool empty = true;
  bool nativeFallbackReported = false;
  bool contourMode = false;
  bool clipPathContent = false;
  bool suppressLeafTransform = false;
  bool hostedCompiledTransform = false;
  const SVGTransformTrackPlan* hostedCompiledTransformPlan = nullptr;
  std::vector<std::string> hostedCompiledTransformIds = {};
  const SVGPreparedCompiledRecord* compiledRecord = nullptr;
  std::unordered_map<std::string, std::string> compiledOutputIds = {};
  // The clip/mask representation of a non-centered stroke needs a doubled vector width so the
  // surviving half keeps the authored width.
  double alignmentStrokeScale = 1;
  float resolutionScale = 1;
};

}  // namespace pagx
