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

#include <memory>
#include <string>
#include <unordered_set>
#include <vector>
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGDocumentEffectPlan.h"
#include "pagx/svg/SVGDocumentTypes.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/types/Matrix.h"
#include "pagx/types/Rect.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/TextPaintUtils.h"
#include "pagx/utils/TextUtils.h"
#include "tgfx/core/PathGeometry.h"
#include "vector/VectorScope.h"

namespace pagx {

class ColorSource;
class ColorStop;
class Element;
class Ellipse;
class Fill;
class Image;
class ImagePattern;
class Font;
class Layer;
class LayerFilter;
class LayerStyle;
class ModifierResolver;
class SVGAnimationWriter;
class Node;
class PAGXDocument;
class Path;
class Rectangle;
class Stroke;
class Text;
class TextBox;
class TextModifier;
class XMLBuilder;
struct GlyphDrawItem;
struct GlyphPaintStyle;
struct Woff2FontResult;

enum class ImageConsumer;

/**
 * Host services owned by the SVG exporter writer. Ids, diagnostics, image href resolution and
 * reusable layer effect defs stay with the document writer; the emitter only records authoring
 * scope and emits SVG nodes and defs.
 */
class SVGDocumentEmitterHost {
 public:
  virtual ~SVGDocumentEmitterHost() = default;

  virtual std::string generateId(const std::string& prefix) = 0;

  virtual std::string uniqueId(const std::string& desired) = 0;

  virtual std::string uniqueDefinitionId(const std::string& desired) = 0;

  virtual void addWarning(std::string message, const char* reasonCode, SVGDiagnosticAction action,
                          const Node* source) = 0;

  /** Resolves encoded image bytes and pixel dimensions for one authored Image resource. */
  virtual bool resolveImageHref(const Image* image, ImageConsumer consumer,
                                const std::string& instancePath, int* outWidth, int* outHeight,
                                std::string* outHref, bool* mimeRecognized,
                                std::string* outFailureReason) = 0;

  /** Writes the filter/style definitions under the supplied id and returns that id. */
  virtual std::string writeDocumentFilterAndStyleDefs(const std::vector<LayerFilter*>& filters,
                                                      const std::vector<LayerStyle*>& styles,
                                                      const Layer* owner,
                                                      const std::string& filterId) = 0;

  /** Returns the embedded WOFF2 face generated for an authored Font, or null. */
  virtual const Woff2FontResult* matchedWoff2Font(const Font* font) = 0;
};

/** One native <text> run with explicit per-glyph positions and resolved face style. */
struct SVGNativeTextRunSpec {
  std::string text = {};
  std::string xList = {};
  std::string yList = {};
  std::string family = {};
  float fontSize = 0.0f;
  std::string weight = {};
  std::string style = {};
  bool overrideFamily = false;
};

/**
 * Static document emitter for authored PAGX layers. It walks resolved authoring elements with
 * ModifierResolver, resolves painter scope in placement order and writes SVG shapes, glyph paths,
 * gradients, image patterns and stroke-alignment defs into the document builder. All state is
 * authoring identity and document output; no runtime draw list is read.
 */
class SVGDocumentEmitter {
 public:
  SVGDocumentEmitter(XMLBuilder* defs, SVGDocumentEmitterHost* host, PAGXDocument* document,
                     const SVGExportOptions& options, bool rejectUnsupported, bool bakeUnsupported,
                     std::shared_ptr<SVGExportBudget> budget, size_t maxGeneratedElements,
                     int indentSpaces);
  ~SVGDocumentEmitter();

  SVGDocumentEmitter(const SVGDocumentEmitter&) = delete;
  SVGDocumentEmitter& operator=(const SVGDocumentEmitter&) = delete;

  void setBaseTransform(const Matrix& matrix);
  void setFoldedLayerId(const std::string& layerId);
  void setClipPathContent(bool clipPathContent);
  void setDefinitionBody(bool definitionBody);
  void setInstancePath(const std::string& instancePath);
  const std::string& instancePath() const;

  /** Shares the document writer's animation compiler for element, painter and text tracks. */
  void setAnimationWriter(SVGAnimationWriter* writer);

  /** Sets the owning layer contents used for modifier rebake and text layout checks. */
  void setLayerContents(const std::vector<Element*>* contents);

  /** Supplies document-level source channels available to layer effect planning. */
  void setEffectSourceInputs(const SVGDocumentEffectSourceInputs& inputs);

  /** Sets the document layer path used by provenance identity attributes. */
  void setLayerPath(const std::string& layerPath);

  /** Emits the static contents of one layer for one placement pass. */
  void writeLayerContents(XMLBuilder& out, const Layer* layer, const Matrix& transform, float alpha,
                          LayerPlacement targetPlacement, bool acceptAnyPlacement);

  /** Emits a mask layer body once, using every painter regardless of placement. */
  void writeMaskLayerContents(XMLBuilder& out, const Layer* layer, const Matrix& transform);

  /** Emits a filled contour body for a clipPath definition. */
  void writeClipPathLayerContents(XMLBuilder& out, const Layer* layer, const Matrix& transform);

  /**
   * Plans and emits the layer's filter/style graph. Bounds are in the layer's parent space when
   * the filter is attached to a separate wrapper element.
   */
  std::string writeLayerEffectDefs(const Layer* layer, bool boundsInParentSpace = false);

  bool failed() const;
  const std::string& failureReason() const;

  /** Structural prediction for folding a static layer id onto its single emitted element. */
  static bool CanEmitSingleElement(const std::vector<Element*>& contents);

 private:
  struct AccumulatedGeometry {
    const Element* element = nullptr;
    const Element* source = nullptr;
    std::vector<const Element*> sources = {};
    Matrix transform = {};
    Matrix bindingTransform = {};
    float alpha = 1.0f;
    float outerAlpha = 1.0f;
    float paintLengthScale = 1.0f;
    const TextBox* textBox = nullptr;
    std::vector<GlyphPaintStyle> glyphStyles = {};
    std::vector<GlyphTransformOverride> glyphTransforms = {};
    std::vector<const TextModifier*> appliedTextModifiers = {};
    bool textModifierApplied = false;
    bool textPathApplied = false;
    std::vector<SVGDocumentRepeaterCopy> copies = {};
    std::vector<SVGGroupTransformStep> groupSteps = {};
  };

  struct PendingOutput {
    FillStrokeInfo fs = {};
    size_t begin = 0;
    size_t end = 0;
    float alpha = 1.0f;
    size_t paintGroupStepCount = 0;
  };

  struct ScopeEntryHost {
    using Scope = std::vector<AccumulatedGeometry>;
    using Matrix = ::pagx::Matrix;

    tgfx::evaluation::VectorScopeRole scopeRole(const AccumulatedGeometry& entry) const;
    size_t scopeBoundary(const Scope& scope) const {
      return scope.size();
    }
    Matrix scopeComposeMatrix(const Matrix& outer, const Matrix& inner) const {
      return outer * inner;
    }
  };

  using ScopeFrame = tgfx::evaluation::VectorScopeFrame<ScopeEntryHost>;

  struct ScopeTextCollector {
    std::vector<size_t> indices = {};
    bool visit(size_t index, const AccumulatedGeometry& entry);
  };

  struct SharedVectorScopeBuilder;
  struct SharedVectorModifierHost;
  struct SharedVectorMergeHost;
  struct SharedVectorCopyCountHost;
  struct SharedVectorCopyEmitHost;

  void report(const std::string& message, const char* reasonCode, SVGDiagnosticAction action,
              const Node* source = nullptr);
  bool budgetFailed() const;

  std::vector<Element*> resolveElements(const std::vector<Element*>& elements);
  void writeElements(XMLBuilder& out, const std::vector<Element*>& elements,
                     const Matrix& transform, float alpha, float outerAlpha,
                     const TextBox* parentTextBox, LayerPlacement targetPlacement,
                     bool acceptAnyPlacement);
  bool writeSharedVectorScope(XMLBuilder& out, const std::vector<Element*>& elements,
                              const Matrix& transform, float alpha, float outerAlpha,
                              LayerPlacement targetPlacement, bool acceptAnyPlacement);
  void reportSharedVectorScopeFailure();
  void processVectorScope(XMLBuilder& out, const std::vector<Element*>& elements,
                          const ScopeFrame& frame, float outerAlpha, const TextBox* parentTextBox,
                          std::vector<AccumulatedGeometry>& accumulator,
                          LayerPlacement targetPlacement, bool acceptAnyPlacement);
  void flushPendingOutputs(XMLBuilder& out, const std::vector<AccumulatedGeometry>& accumulator);
  bool canMergeNativeTextFillStroke(const std::vector<PendingOutput>& outputs, size_t index,
                                    const std::vector<AccumulatedGeometry>& accumulator) const;
  bool fillPendingNeedsGlyphOutline(const std::vector<PendingOutput>& outputs, size_t index,
                                    const std::vector<AccumulatedGeometry>& accumulator) const;
  void emitGeometryWithFs(XMLBuilder& out, const AccumulatedGeometry& entry,
                          const FillStrokeInfo& fs, float alpha, size_t paintGroupStepCount,
                          bool forceGlyphOutline = false);

  void applyPaintColor(XMLBuilder& out, const char* paintAttr, const ColorSource* color,
                       float painterAlpha, BlendMode blendMode, const Rect& shapeBounds,
                       float alphaMultiplier, std::string* p3Style);
  void applyFillAttributes(XMLBuilder& out, const Fill* fill, const Rect& shapeBounds,
                           std::string* p3Style, float alphaMultiplier);
  void applyStrokeAttributes(XMLBuilder& out, const Stroke* stroke, const Rect& shapeBounds,
                             std::string* p3Style, float alphaMultiplier);
  void applyPainters(XMLBuilder& out, const FillStrokeInfo& fs, const Rect& shapeBounds,
                     float alpha);
  void applyP3Style(XMLBuilder& out, const std::string& p3Style);
  void applyElementIdentity(XMLBuilder& out, const Element* source, const FillStrokeInfo& fs,
                            size_t glyphOrdinal = 0, bool glyphOverlay = false);
  void finishShapeElement(XMLBuilder& out, const FillStrokeInfo& fs, float alpha);

  bool prepareGroupTransformAnimation(XMLBuilder& out, const AccumulatedGeometry& entry);
  bool writeGroupTransformAnimates(XMLBuilder& out);
  bool hasPendingElementAnimates(const FillStrokeInfo& fs, const Element* shapeSource,
                                 bool shapeGeometryAnimated) const;
  bool writePendingElementAnimates(XMLBuilder& out, const FillStrokeInfo& fs, float alpha,
                                   const Element* shapeSource, bool shapeGeometryAnimated);
  bool hasPathDataAnimation(const AccumulatedGeometry& entry, SVGSampledDataTrack* track,
                            bool* directPath, bool* directPolystar);
  void writePathDataAnimates(XMLBuilder& out, const AccumulatedGeometry& entry,
                             const SVGSampledDataTrack& track, bool directPath,
                             bool directPolystar);
  void writePathFillElement(XMLBuilder& out, const std::string& data, const Rect& bounds,
                            const Matrix& m, const FillStrokeInfo& fs, float alpha,
                            const Element* source, bool dataAnimated,
                            const SVGSampledDataTrack& dataTrack, bool directPath,
                            bool directPolystar);
  bool textNeedsChildAnimates(const Text* text, const FillStrokeInfo& fs) const;
  bool finishTextElement(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs, float alpha,
                         const std::string& textContent = {});
  std::string elementSlotPath(const Element* element) const;
  bool emitNativeTextRuns(XMLBuilder& out, const Text* text,
                          const std::vector<SVGNativeTextRunSpec>& runs, const FillStrokeInfo& fs,
                          const Matrix& m, float alpha);
  bool writeTextVariantAnimates(XMLBuilder& out, const Text* text,
                                const SVGTextVariantAnimation& animation, const FillStrokeInfo& fs,
                                const Matrix& m, float alpha,
                                const std::vector<GlyphPaintStyle>& styles,
                                bool forceGlyphOutline = false);
  bool textVariantScopeFailure(const Text* text, const FillStrokeInfo& fs,
                               const std::vector<GlyphPaintStyle>& styles,
                               const std::vector<GlyphTransformOverride>& transforms,
                               std::string* reason) const;
  bool rejectTextVariantAnimation(const Text* text, const std::string& reason);
  bool animationIsStrict() const;
  bool reportAdaptiveDashAnimationConflict(const std::string& message, const Node* source,
                                           bool drop);
  bool reportAdaptiveDashMaterializeFailure(const std::string& message, const Node* source);
  bool writeGlyphDrawItems(XMLBuilder& out, const Text* text,
                           const std::vector<GlyphDrawItem>& items, const FillStrokeInfo& fs,
                           float alpha, const Matrix& m,
                           const std::vector<GlyphPaintStyle>& styles);
  void writeNativeText(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m,
                       float alpha, const std::vector<GlyphTransformOverride>& transforms,
                       bool* handled);
  bool writeAuthoredNativeText(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs,
                               const Matrix& m, float alpha,
                               const std::vector<GlyphTransformOverride>& transforms);
  bool canEmitNativeText(const Text* text) const;
  bool canMergeOutlineText(const AccumulatedGeometry& entry, const FillStrokeInfo& fs) const;
  bool canHostGroupOpacityOnElement(const AccumulatedGeometry& entry, const FillStrokeInfo& fs,
                                    size_t paintGroupStepCount, float* staticOpacity) const;
  void writeMergedOutlineText(XMLBuilder& out,
                              const std::vector<const AccumulatedGeometry*>& entries,
                              const FillStrokeInfo& fs, float alpha);
  bool hasTextGlyphAnimates(const FillStrokeInfo& fs) const;
  bool resolveTextModifierTranslationHost(const Text* text, size_t glyphIndex,
                                          const FillStrokeInfo& fs, const TextModifier** modifier,
                                          float* factor,
                                          std::vector<const TextModifier*>* scopeModifiers) const;
  bool hasTextModifierTranslationHost(const Text* text, size_t glyphIndex,
                                      const FillStrokeInfo& fs) const;
  bool writeTextGlyphAnimates(XMLBuilder& out, const Text* text, size_t glyphIndex,
                              const Matrix& baseTransform, const FillStrokeInfo& fs, float alpha,
                              bool relativeTransform = false, bool translationHost = false);
  void writePolystarPointCountBranches(XMLBuilder& out, const class Polystar* star,
                                       const FillStrokeInfo& fs, const Matrix& m, float alpha);
  void writeWoff2Text(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m,
                      float alpha, const std::vector<GlyphTransformOverride>& transforms,
                      bool* handled);

  void writeRectangle(XMLBuilder& out, const Rectangle* rect, const FillStrokeInfo& fs,
                      const Matrix& m, float alpha);
  void writeRectangleElement(XMLBuilder& out, float x, float y, float w, float h, float roundness,
                             const Matrix& m, const FillStrokeInfo& fs, float alpha,
                             bool forcePath = false, bool reversed = false);
  void writeEllipse(XMLBuilder& out, const Ellipse* ellipse, const FillStrokeInfo& fs,
                    const Matrix& m, float alpha);
  void writeEllipseStart(XMLBuilder& out, float cx, float cy, float rx, float ry, const Matrix& m);
  void writeEllipseElement(XMLBuilder& out, float cx, float cy, float rx, float ry, float x,
                           float y, float w, float h, const Matrix& m, const FillStrokeInfo& fs,
                           float alpha, bool forcePath = false, bool reversed = false);
  void writePathShapeElement(XMLBuilder& out, const std::string& data, const Rect& bounds,
                             const Matrix& m, const FillStrokeInfo& fs, float alpha);
  void writePath(XMLBuilder& out, const Path* path, const FillStrokeInfo& fs, const Matrix& m,
                 float alpha);
  void writeDashedStrokePath(XMLBuilder& out, const tgfx::Path& path, const Matrix& m,
                             const Stroke* stroke, float alpha, bool animateStroke = true,
                             const Node* shapeSource = nullptr);
  void writeText(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m,
                 float alpha, const std::vector<GlyphPaintStyle>& styles,
                 const std::vector<GlyphTransformOverride>& transforms,
                 bool forceGlyphOutline = false);
  bool writeGlyphGeometry(XMLBuilder& out, const Text* text, float originX, float originY,
                          const FillStrokeInfo& fs, float alpha, const Matrix& m,
                          const std::vector<GlyphPaintStyle>& styles,
                          const std::vector<GlyphTransformOverride>& transforms);
  void writeGlyphOutlinePath(XMLBuilder& out, const GlyphDrawItem& item, const FillStrokeInfo& fs,
                             float alpha, bool overlay, const GlyphPaintStyle* style,
                             bool fitGradientToRun, bool forceStrokeNone = false);

  void writeAlignmentDefsPath(XMLBuilder& out, const std::string& data, const char* fill,
                              const SVGSampledDataTrack* dataTrack, bool directPath,
                              bool directPolystar);
  bool resolveAlignedStrokeMaskWindow(const Rect* geometryBounds, const Stroke* stroke,
                                      float widthScale, Rect* outWindow);
  std::string writeStrokeAlignmentDefs(const std::string& geometryData, const Rect* geometryBounds,
                                       const Stroke* stroke, float widthScale,
                                       tgfx::StrokeClipMode clipMode,
                                       const SVGSampledDataTrack* dataTrack, bool directPath,
                                       bool directPolystar);
  struct StrokeTransformHost {
    bool wrapped = false;
    bool savedSuppress = false;
    bool savedGroupActive = false;
    bool savedGroupHosted = false;
    bool savedGroupTransformWritten = false;
  };
  void openStrokeTransformHost(XMLBuilder& out, const Matrix& m, StrokeTransformHost* host);
  void closeStrokeTransformHost(XMLBuilder& out, StrokeTransformHost* host);
  void writeAlignedStrokeBand(XMLBuilder& out, const tgfx::Path& geometry, const Stroke* stroke,
                              const Matrix& m, const FillStrokeInfo& fs, float alpha,
                              const Node* shapeSource = nullptr);
  void writeAlignedStrokeHost(XMLBuilder& out, const Rect& localRect, float roundness,
                              const Matrix& m, const FillStrokeInfo& fs, float alpha,
                              bool isEllipse);

  void writeGradientStops(const std::vector<ColorStop*>& stops, bool allowAnimations);
  void finishGradientDef(const Node* gradient, const Matrix& matrix,
                         const std::vector<ColorStop*>& stops, bool fitsToGeometry);
  void writeColorSourceDef(const ColorSource* source, const std::string& id);
  std::string writeImagePatternDef(const ImagePattern* pattern, const Rect& shapeBounds);
  std::string getColorSourceRef(const ColorSource* source, float* outAlpha,
                                const Rect& shapeBounds);

  XMLBuilder* _defs = nullptr;
  SVGDocumentEmitterHost* _host = nullptr;
  SVGAnimationWriter* _animator = nullptr;
  bool _rejectUnsupported = false;
  bool _bakeUnsupported = false;
  bool _embedFontsAsWoff2 = true;
  bool _outlineTextAsLayer = false;
  bool _includeProvenance = false;
  SVGTextExportMode _textMode = SVGTextExportMode::Native;
  std::shared_ptr<SVGExportBudget> _budget = nullptr;
  std::unique_ptr<ModifierResolver> _resolver = nullptr;
  size_t _maxGeneratedElements = 200000;
  int _indentSpaces = 2;

  Matrix _baseTransform = {};
  std::string _foldedLayerId = {};
  bool _foldedIdPending = false;
  bool _clipPathContent = false;
  bool _definitionBody = false;
  std::string _instancePath = "root";
  Rect _gradientUserSpaceBounds = {};
  Matrix _currentPaintMatrix = {};
  Matrix _currentPaintSpace = {};
  std::string _currentClipPathId = {};
  std::string _currentMaskId = {};
  bool _rejected = false;
  std::string _failureReason = {};

  std::vector<PendingOutput> _pendingOutputs = {};
  std::vector<SVGDocumentRepeaterCopy> _activeCopies = {};
  std::vector<SVGGroupTransformStep> _groupSteps = {};
  const std::vector<Element*>* _layerContents = nullptr;
  SVGDocumentEffectSourceInputs _effectSourceInputs = {};
  std::string _layerPath = {};
  const PAGXDocument* _document = nullptr;

  const AccumulatedGeometry* _currentEntry = nullptr;
  size_t _currentPaintGroupStepCount = 0;
  bool _elementGroupOpacityHosted = false;
  float _hostedGroupOpacity = 1.0f;
  bool _suppressElementTransform = false;
  bool _currentShapeGeometryAnimated = false;
  bool _animatedAlignedStrokeHost = false;
  float _strokeWidthScale = 1.0f;
  float _paintLengthScale = 1.0f;
  SVGTransformTrackPlan _currentGroupPlan = {};
  std::vector<std::string> _currentGroupHostIds = {};
  bool _currentGroupHosted = false;
  bool _currentGroupTransformActive = false;
  bool _currentGroupTransformWritten = false;
  std::unordered_set<const Text*> _nativeFallbackReported = {};
  std::unordered_set<std::string> _textVariantScopeReported = {};
};

}  // namespace pagx
