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

#include <array>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/html/FontSignature.h"
#include "pagx/html/HTMLBuilder.h"
#include "pagx/html/HTMLPlusDarkerRenderer.h"
#include "pagx/html/HTMLTextureFilterRenderer.h"
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/types/Alignment.h"
#include "pagx/types/Arrangement.h"
#include "pagx/types/MergePathMode.h"
#include "pagx/types/Padding.h"
#include "pagx/types/Rect.h"
#include "pagx/types/SelectorTypes.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "tgfx/core/Rect.h"

namespace pagx {

class Animation;
class AnimationObject;
class Group;
struct LayerBuildResult;
class MemZipWriter;
class HTMLWriterContext;
class LinearGradient;
class RadialGradient;
class ConicGradient;
class Polystar;
class Repeater;
class RoundCorner;
class Text;
class TextBox;
class TextModifier;
class TextPath;
class TrimPath;
class DropShadowStyle;
class InnerShadowStyle;

//==============================================================================
// Shared static utility functions
//==============================================================================

void ColorToRGB(const Color& color, int& r, int& g, int& b);
std::string ColorToHex(const Color& color);
std::string ColorToSVGHex(const Color& color);
std::string ColorToRGBA(const Color& color, float extra = 1.0f);
std::string CSSStops(const std::vector<ColorStop*>& stops);
std::string MatrixToCSS(const Matrix& m);
std::string MatrixTransformToCSS(const Matrix& m);
std::string Matrix3DToCSS(const Matrix3D& m);
const char* BlendModeToMixBlendMode(BlendMode mode);

std::string LayerTransformCSS(const Layer* layer);

const char* AlignmentToCSS(Alignment alignment);
const char* ArrangementToCSS(Arrangement arrangement);
std::string PaddingToCSS(const Padding& padding);

/**
 * Returns true if the text content's first strong directional character is RTL (Hebrew, Arabic,
 * etc.). Used to emit `direction:rtl` on TextBox containers so the browser's Unicode BiDi
 * algorithm aligns paragraphs to the right, matching PAGX's tgfx layout behaviour.
 */
bool TextStartsWithRTL(const std::string& utf8Text);

std::string GetImageSrc(const Image* image, HTMLWriterContext* ctx);
// DetectImageMime / IsSupportedImageMime now live in pagx/utils/ImageMime.h.
// Include that header directly when sniffing image data.

/**
 * Decodes just the header of the given image to recover its native pixel dimensions. Returns
 * {0, 0} when the image is missing, unreadable, or in a format tgfx cannot decode. Used by the
 * CSS ImagePattern branch to emit `background-size` in absolute pixels so repeat tiling matches
 * tgfx's texture-coordinate transform exactly.
 */
std::pair<int, int> GetImageNativeSize(const Image* image);

std::string EscapeCSSUrl(const std::string& url);

std::string BuildPolystarPath(const Polystar* ps);
std::string GetPathSVGString(const Path* path);
// Reverses the winding direction of a PathData and returns the SVG path string.
// Used for counter-clockwise stroke-clip paths that require inverted winding.
std::string ReversePathDataToSVGString(const PathData& pathData);
std::string RectToPathData(const Rectangle* r);
std::string RectangleClipPath(const Rectangle* rect, float width, float height,
                              const std::array<float, 4>& radii);
std::string EllipseToPathData(const Ellipse* e);
// Formats corner radii in [top-left, top-right, bottom-right, bottom-left] order as a CSS
// border-radius value: a single "<r>px" when uniform, otherwise "<tl>px <tr>px <br>px <bl>px".
std::string RectangleRadiiToCss(const std::array<float, 4>& radii);
// Per-frame geometry values, so a path can be rebuilt from animated channels instead of the
// authored ones. Anything left unset falls back to the node's own value.
struct GeometryOverrides {
  bool hasPosition = false;
  Point position = {};
  bool hasSize = false;
  float width = 0.0f;
  float height = 0.0f;
  bool hasRoundness = false;
  std::array<float, 4> roundness = {};
};

// Per-frame values of a Polystar, so its outline can be rebuilt from animated channels.
struct PolystarValues {
  float centerX = 0.0f;
  float centerY = 0.0f;
  float pointCount = 0.0f;
  float outerRadius = 0.0f;
  float innerRadius = 0.0f;
  float outerRoundness = 0.0f;
  float innerRoundness = 0.0f;
  float rotation = 0.0f;
};

PolystarValues PolystarValuesFrom(const Polystar* ps);
std::string BuildPolystarPath(const Polystar* ps);
std::string BuildPolystarPath(const Polystar* ps, const PolystarValues& values);
// `forceCurves` emits cubic segments even at roundness 0. A zero roundness draws straight `L`
// segments, a different command structure from the curved outline beside it, and CSS only
// interpolates `d` between paths of the same structure. The collapsed cubic is the same line to the
// eye, so an animated roundness can then describe its whole bend with the authored keys alone.
std::string BuildPolystarPath(const Polystar* ps, const PolystarValues& values, bool forceCurves);

void GeoToPathData(const Element* element, NodeType type, PathData& output);
void GeoToPathData(const Element* element, NodeType type, PathData& output,
                   const GeometryOverrides* overrides, bool forceCurves = false);
void ReversePathData(const PathData& pathData, PathData& output);
void ApplyRoundCorner(const PathData& pathData, float radius, PathData& output);
std::string TransformPathDataToSVG(const PathData& pathData, const Matrix& m);

// True when a CSS filter function reproduces this stage exactly. The static writer decides from it
// which stages have to go into a residual def, and the animation pass decides from the same answer
// which stages it may rewrite per frame, so the two can never disagree.
bool IsCssAnimatableFilter(const LayerFilter* filter);

// True when a layer's alpha multiplies into every paint instead of into one group surface: with
// `groupOpacity=false` two overlapping paints at 0.5 composite to 0.75, not 0.5. A filter makes the
// runtime composite the layer offscreen first, so its alpha lands on that one surface instead.
// The static writer decides from it which layer hands its alpha down, and the animation pass from
// the same answer whether the layer can fade through a variable.
bool LayerFadesOnPaints(const Layer* layer);

// Returns the transform matrix of the i-th copy produced by a Repeater, using the same formula
// writeRepeater applies per copy: anchor recenter + scale^prog + rotate*prog + position*prog.
// `i` is the raw loop index; the order (AboveOriginal vs BelowOriginal) and offset are folded in.
Matrix BuildRepeaterCopyMatrix(const Repeater* rep, int i);
// Same matrix with the repeater rotation replaced, so an animated rotation can recompose a copy
// without mutating the node.
Matrix BuildRepeaterCopyMatrix(const Repeater* rep, int i, float rotation);
// Core form: `prog` is the progressive index (copy index plus the repeater offset). An animated
// `copies` moves each copy's index, so the caller resolves prog per frame.
Matrix BuildRepeaterCopyMatrixAtProg(const Repeater* rep, float prog, float rotation);

// The repeater values a frame can drive. Every entry falls back to the authored value, so the static
// path and the animated path share one matrix builder.
struct RepeaterValues {
  float anchorX = 0.0f;
  float anchorY = 0.0f;
  float positionX = 0.0f;
  float positionY = 0.0f;
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  float rotation = 0.0f;
  // `offset` shifts every copy's progressive index (copy index + offset).
  float offset = 0.0f;
  float startAlpha = 1.0f;
  float endAlpha = 1.0f;
};

RepeaterValues RepeaterValuesFrom(const Repeater* rep);
Matrix BuildRepeaterCopyMatrixAtProg(const Repeater* rep, float prog, const RepeaterValues& values);

float ComputePathLength(const PathData& pathData);
float ComputePathSignedArea(const PathData& pathData);
bool IsPathClockwise(const PathData& pathData);
float ComputeCubicBezierLength(Point p0, Point p1, Point p2, Point p3, int depth = 0);
float ComputeQuadBezierLength(Point p0, Point p1, Point p2);

// Text helpers
struct CSSFontProps {
  int weight = 400;
  bool italic = false;
  bool oblique = false;

  // Returns CSS font-weight value: "normal" for 400, "bold" for 700, numeric string otherwise.
  std::string weightString() const {
    if (weight == 400) return "normal";
    if (weight == 700) return "bold";
    return std::to_string(weight);
  }
};

CSSFontProps ParseFontStyleToCSS(const std::string& fontStyle);
float ApplySelectorShape(SelectorShape shape, float t);
float CombineSelectorValues(SelectorMode mode, float a, float b);
float ComputeRangeSelectorFactor(const RangeSelector* selector, size_t glyphIndex,
                                 size_t totalGlyphs);
// Same factor with the range values supplied by the caller, so an animated start / end / offset can
// be evaluated without mutating the node.
float ComputeRangeSelectorFactor(const RangeSelector* selector, size_t glyphIndex,
                                 size_t totalGlyphs, float start, float end, float offset);
// Same with the falloff shaping supplied too: `easeIn`/`easeOut` bend the triangle curve and
// `weight` scales the whole factor, so an animated selector has to evaluate them per frame.
float ComputeRangeSelectorFactor(const RangeSelector* selector, size_t glyphIndex,
                                 size_t totalGlyphs, float start, float end, float offset,
                                 float easeIn, float easeOut, float weight);

struct ArcLengthLUT {
  std::vector<float> arcLengths = {};
  std::vector<Point> positions = {};
  std::vector<float> tangents = {};
  float totalLength = 0.0f;
};

ArcLengthLUT BuildArcLengthLUT(const PathData& pathData, int samplesPerSegment = 16);
void SampleArcLengthLUT(const ArcLengthLUT& lut, float arcLength, Point* outPos, float* outTangent,
                        bool closed = false);

//==============================================================================
// HTMLWriterContext
//==============================================================================

// Registered custom property a distributing layer animates. Each paint reads it in its own
// `opacity`, so `groupOpacity=false` fades every paint on its own and an overlap keeps the opacity
// the second paint adds. The animation publishes a ratio, hence the `1` fallback.
inline constexpr const char* kFadeVariableName = "--pagx-fade";

// `groupOpacity=false` layer alpha reaches the paints, not a container: the emitted value has to
// read the animated variable instead of a literal.
// Opacity of one paint. Every fading ancestor contributes a variable, and the paint multiplies all
// of them: a single shared name made an inner layer's rule replace the outer layer's value instead
// of compounding with it (R16).
std::string PaintOpacityCss(const std::vector<std::string>& fadeVars, float value);
// The same declaration without the leading separator, for a `style` attribute of its own.
std::string PaintOpacityDeclaration(const std::vector<std::string>& fadeVars, float value);

class HTMLWriterContext {
 public:
  // The single document-level answer to "is this export animating?". Set once by the animation
  // session, which decides it from the playable animations it indexed - including the ones that live
  // inside a Composition, and excluding the ones that cannot play.
  //
  // Everything that only exists to serve animations asks this field: the residual filter defs, the
  // per-paint fade variables, and the corrected static forms the animation frames build on. The
  // separate question "will any element have its own attributes rewritten per frame?" is answered by
  // a non-empty `animation.elementIds` (that set is only filled for non-Layer targets), which is what
  // the coalesced viewport and the `<path>` forcing need.
  bool animationsActive = false;
  // Whether the export turns the document's authored animations into CSS. Off unless the caller
  // asks for them: the importer defaults the same way, and a static frame is the historical
  // output of every exporter entry point.
  // Fade variables of the layers that currently distribute their alpha to their paints, outermost
  // first. A paint multiplies all of them, so nested fading layers compound (R16).
  std::vector<std::string> fadeVars = {};
  // Name a layer publishes its animated alpha under. Stable per layer, and distinct per layer, so
  // two fading layers never overwrite each other's value.
  std::unordered_map<const Layer*, std::string> fadeVarNames = {};
  unsigned fadeVarCounter = 0;
  float docWidth = 0;
  float docHeight = 0;
  std::map<const Stroke*, std::unordered_set<const TrimPath*>> ignoredDashTrims = {};
  std::unordered_set<const Composition*> visitedCompositions = {};

  // Guard against runaway recursion through writeLayer / writeGroup / writeComposition /
  // writeElements. 512 frames keeps well below an 8 MB default thread stack even if each frame
  // consumes a few KB. Exceeding this limit causes the current subtree to be silently skipped.
  int recursionDepth = 0;
  static constexpr int MAX_RECURSION_DEPTH = 512;

  // Static-image rasterization config derived by HTMLExporter from the caller-supplied
  // resourceDir. `staticImgDir` is the absolute filesystem path where PNG assets are written;
  // `staticImgUrlPrefix` is the relative URL prefix that the generated HTML uses to reference
  // them (derived as the directory's basename + '/'). The resourceDir is mandatory at the
  // public API boundary, so both fields are non-empty when HTMLWriter runs in ToHTML mode.
  // In ToData mode staticImgDir is left empty (resources go to the ZIP writer instead) while
  // staticImgUrlPrefix stays set so writeResource can prepend it to ZIP entry names.
  std::string staticImgDir = {};
  std::string staticImgUrlPrefix = {};

  // ToData sets this ZIP writer; ToHTML leaves it null and writes resources to
  // staticImgDir. HTML export currently supports no other resource writer.
  MemZipWriter* zipWriter = nullptr;

  // ToData only: first resource write failure, if any. An archive is all-or-nothing
  // (design spec section 8), so any failed ZIP entry write fails the whole ToData call.
  std::string zipWriteError = {};

  bool hasResourceOutput() const {
    return zipWriter != nullptr || !staticImgDir.empty();
  }

  // Writes a resource. relativePath is relative to the resource root (ToHTML:
  // staticImgDir; ToData: the ZIP root) and may contain '/'-separated sub
  // directories. In ToData mode the ZIP entry name is staticImgUrlPrefix +
  // relativePath, keeping archive entries and HTML URLs in sync. Falls back
  // to the original write-to-disk behavior when zipWriter is null.
  bool writeResource(const std::string& relativePath, const void* bytes, size_t size,
                     std::string* errorMsg);

  float rasterScale = 2.0f;

  // Cache: source absolute file path → assigned filename inside staticImgDir. Used by
  // GetImageSrc to deduplicate identical source paths (one source copied at most once per
  // document) and to track filenames claimed by Texture rasters or external copies. Distinct
  // sources sharing a basename receive disambiguated copies (e.g. "logo.png", "logo_1.png").
  std::unordered_map<std::string, std::string> externalImageCopies = {};
  std::unordered_set<std::string> resourceClaimedNames = {};

  // ToData only: Image* → assigned assets/ filename, so one Image is embedded
  // at most once into the archive.
  std::unordered_map<const Image*, std::string> externalImageAssets = {};

  // Per-plusDarker-Layer backdrop data registered by HTMLPlusDarkerRenderer before the writer
  // walks the tree. When a Layer pointer is present here, the writer emits an SVG filter that
  // composites the backdrop via feImage + feComposite arithmetic instead of the mix-blend-mode
  // approximation.
  std::unordered_map<const Layer*, PlusDarkerBackdrop> plusDarkerBackdrops = {};
  std::unordered_map<const Layer*, BakedTextureLayer> bakedTextureLayers = {};

  // Shared PAGX -> tgfx build used by Texture rasterization and filter-region calculation.
  std::shared_ptr<LayerBuildResult> layerBuildResult = nullptr;

  // Layers referenced as masks define clip geometry rather than visible content. Alpha and luminance
  // mask roots with an effective TextureFilter are rasterized for writeMaskCSS, while contour masks
  // remain geometry-only. The DOM writer shares this set so mask layers never appear as content.
  std::unordered_set<const Layer*> maskReferenceLayers = {};
  // Masks referenced by more than one layer instance, and every layer whose subtree contains one.
  // tgfx gives a mask layer a single maskOwner, so baking such a subtree from LayerBuilder would
  // drop the mask from all but the last owner; these scopes fall back to vector masks instead.
  std::unordered_set<const Layer*> sharedMaskLayers = {};
  std::unordered_set<const Layer*> sharedMaskSubtrees = {};

  // Set by writeLayer before calling writeRepeater, when the layer div was shifted into
  // negative quadrants to cover every Repeater copy's union bounds. Each copy's transform
  // must be prepended with `translate(-repeaterOriginOffset)` so its in-content origin still
  // maps to the layer origin in world space. Reset to (0, 0) when no shift was applied.
  float repeaterOriginOffsetX = 0;
  float repeaterOriginOffsetY = 0;

  // Set by writeLayer at the same time as repeaterOriginOffset, but NOT cleared by writeRepeater.
  // Child layers (layer->children) inside a Repeater-expanded parent div need to add this offset
  // to their own renderPos so they stay at the correct document position despite the parent div
  // having been shifted up/left by the Repeater union-bounds expansion.
  // Consumed (read + cleared) by each child writeLayer call, then re-set for the next sibling
  // by the parent writeLayerInner child loop before each writeLayer invocation.
  float childLayerOffsetX = 0;
  float childLayerOffsetY = 0;

  // Saved copy of childLayerOffset for the current layer's children, set immediately after the
  // Repeater offset is computed. The child loop uses this to restore childLayerOffset before each
  // sibling writeLayer call (childLayerOffset is consumed/cleared on each invocation).
  float savedChildLayerOffsetX = 0;
  float savedChildLayerOffsetY = 0;

  // Set by writeLayer before emitting the layer's contents. When non-empty, the layer has hoisted
  // font CSS onto its own style attribute, so child Text spans should skip the font-* properties
  // that are already covered by this signature. Reset to empty when leaving the layer.
  FontSignature fontHoistSignature = {};

  // Font* → Woff2FontResult mapping. Populated by HTMLExporter's pre-processing pass for every
  // embedded vector Font resource. writeEmbeddedShapeGlyphs checks this mapping to decide whether
  // to emit @font-face + PUA <span> (WOFF2 path) or fall back to the SVG <path> path.
  std::unordered_map<const Font*, Woff2FontResult> woff2Fonts = {};

  // Text nodes whose data-pagx-text host metadata has already been emitted. The attribute marks
  // "one restored Text" and must appear at most once per node, while writeLayerContents runs a
  // Background and a Foreground pass over the same element list and both passes can paint the
  // same Text (its Fill and Stroke may sit in different placements). A second host would be
  // restored as a second Text, duplicating the content on round-trip, so later occurrences are
  // marked as parts instead.
  std::unordered_set<const Text*> textHostsEmitted = {};

  // Cache: path d-string → assigned ID in global <defs>. Used to deduplicate repeated SVG paths
  // (e.g. from Repeater nodes) by emitting <path id="p0" d="..."/> once and referencing via <use>.
  std::unordered_map<std::string, std::string> pathDefIds = {};

  // Cache: filter signature → assigned ID in global <defs>. Used to deduplicate repeated
  // <filter> definitions (e.g. multiple layers with identical DropShadowStyle or LayerFilter
  // chain). Signature is a string concatenation of filter parameters, prefixed with the
  // emission-site tag ("chain:", "dss:", "iss:", "issb:") so different sites never collide.
  std::unordered_map<std::string, std::string> filterDefIds = {};
  std::vector<std::string>* warnings = nullptr;
  std::unordered_set<const Layer*> textureFallbackLayers = {};
  std::unordered_map<const Layer*, std::string> textureFallbackReasons = {};

  // Every HTML exporter warning uses the `HTMLExporter: warning:` prefix so callers can classify
  // entries consistently when they are collected in `warnings`.
  void addWarning(std::string message);

  // State that only the animation export needs. Keeping it in one place separates keyframe
  // bookkeeping from the generic writer's own state and lets the session drop it as a unit.
  struct AnimationState {
    // Maps an animated non-Layer element (Group, Fill, Stroke, Text or geometry Element) to the DOM
    // id its tag must carry so the weaving pass can attach `animation` declarations.
    std::unordered_map<const Node*, std::string> elementIds = {};
    // Initially hidden Layers need their contents emitted when a visible channel may show them later.
    std::unordered_set<const Layer*> visibleLayers = {};
    // Layers whose translation comes from an animated `matrix` channel. The matrix already carries
    // the position, so the tag must not also emit left/top from the layer's x/y.
    std::unordered_set<const Layer*> matrixDrivenLayers = {};
    // Layers whose alpha is animated while `groupOpacity` is false: the runtime splits that alpha
    // across the paint hosts, which the export does not do yet (R16). Recorded so the deviation
    // stays visible instead of being hidden by rewriting the authored flag.
    std::unordered_set<const Layer*> groupedAlphaLayers = {};
    // Layers whose animated pose carries the authored x/y inside the transform, so the tag must not
    // also emit them as left/top.
    std::unordered_set<const Layer*> poseDrivenLayers = {};
    // Animation targets that cannot survive replacing their owning Texture layer with one static
    // PNG. A target on the layer's outer DOM host is safe only for transform, alpha, visibility and
    // blend-mode channels; content, effect and descendant animations stay live and therefore make
    // their enclosing layers ineligible for native texture baking.
    std::unordered_set<const Node*> textureBakeUnsafeNodes = {};
    // Every animation target with at least one channel HTML can emit. A normal Texture layer may
    // keep outer-hosted layer channels while its own DOM container is emitted around the baked
    // image, but any target in a descendant or mask subtree prevents an ancestor bake from replacing
    // the DOM those animations need.
    std::unordered_set<const Node*> textureBakeAnimatedNodes = {};
    // Layers whose live animation output requires their normal DOM subtree. The preflight records
    // them so the bake pass keeps descending into children without rasterizing the blocked layer
    // merely because another safe Texture candidate enabled the pass.
    std::unordered_set<const Layer*> textureBakeBlockedLayers = {};
    // Layers whose TextureFilter bake was blocked specifically by live animation. Their
    // approximation path cannot pin the filter region to static runtime bounds.
    std::unordered_set<const Layer*> textureBakeAnimatedLayers = {};
    // Number of tags already emitted for each animated base id.
    std::unordered_map<std::string, size_t> domIdUseCount = {};

    // Animated Paths inside a mask, and the SVG element ids handed to them. A coverage mask (Alpha /
    // Luminance) cannot be expressed as a clip polygon, so such a mask is emitted as an inline SVG
    // <mask> whose geometry is animated by CSS inside the mask.
    // Which Animation owns each AnimationObject. A bundle can merge objects from several animations,
    // and the runtime applies its transform precedence once per animation, so the precedence needs
    // that grouping (R9(b)).
    std::unordered_map<const AnimationObject*, const Animation*> objectOwner = {};
    // Nodes with an animated `alpha` channel. A layer with `groupOpacity=false` distributes its
    // alpha to the children it renders, so such a layer must not merge several draws into one <svg>
    // whose single opacity then applies once for the whole paint.
    std::unordered_set<const Node*> alphaAnimatedNodes = {};
    std::unordered_set<const Path*> maskPaths = {};
    // Mask path node -> how many tags it has already rendered into. A mask source mounted several
    // times renders once per instance, and each copy needs its own DOM id so its keyframes can be
    // scoped to that instance.
    std::unordered_map<const Path*, size_t> maskPathUseCount = {};
    // (mask path, scope) -> the DOM id of the copy rendered in that scope.
    std::map<std::pair<const Path*, size_t>, std::string> maskPathIds = {};
    // Masked layers that own at least one animated mask path. The static writer routes such a layer
    // to the inline <mask> and asks this set instead of re-walking the mask subtree, so the mask
    // traversal lives in one place (the animation index) rather than once per consumer.
    std::unordered_set<const Layer*> animatedMaskHosts = {};
    // Layers placed by a parent's flex layout. Their slot is already applied by flexbox, so an
    // animated transform must not carry it as a translation too.
    std::unordered_set<const Layer*> flexItems = {};
    // Masked layer -> id of the inline <mask> generated for it.
    std::unordered_map<const Layer*, std::string> svgMaskIds = {};
    // RoundCorner node -> the single shape it rounds. The radius animation rebuilds that shape's
    // path per frame, so the emitter needs the geometry the modifier applies to.
    std::unordered_map<const RoundCorner*, const Element*> roundCornerShapes = {};
    // Rectangles whose per-corner radius channels drive their outline; their static tag must be a
    // <path> (a <rect> only supports uniform rx/ry) so the per-frame path data can be rewritten.
    std::unordered_set<const Node*> perCornerAnimatedShapes = {};
    // Rectangles whose uniform roundness or any per-corner radius channel is animated. A smooth
    // rectangle with any animated radius must also use a <path> host because CSS border-radius and
    // SVG rx/ry cannot represent smooth corners at any frame.
    std::unordered_set<const Node*> radiusAnimatedShapes = {};
    // Shape -> the matrix a flattened Group baked into its static path data. The frame rebuilds the
    // same path in the shape's own space, so it has to reapply the matrix the tag no longer carries.
    std::unordered_map<const Element*, Matrix> bakedShapeMatrices = {};

    // A Repeater paints one DOM copy per repetition, so an animated repeater channel is fanned out
    // to every copy instead of one tag. Each copy is recorded with the index it was emitted for.
    struct RepeaterCopy {
      const Repeater* repeater = nullptr;
      int index = 0;
      std::string id = {};
      // Composition mount that rendered this copy. The same source Repeater paints one set of
      // copies per mount, and a bundle may only drive the copies of its own mount.
      size_t scope = 0;
    };
    std::unordered_set<const Repeater*> animatedRepeaters = {};
    // Copies to emit for an animated `copies` channel: the largest count the channel reaches, so
    // every copy that appears during playback already exists in the DOM.
    std::unordered_map<const Repeater*, int> repeaterMaxCopies = {};
    // Repeaters whose copies carry the authored alpha decay. The static writer only decays when a
    // painter already exists before the Repeater, and the frame has to reuse that decision instead
    // of decaying unconditionally.
    std::unordered_set<const Repeater*> repeaterDecays = {};
    std::vector<RepeaterCopy> repeaterCopies = {};

    // A RangeSelector channel moves which glyphs its TextModifier reaches, so it is fanned out to
    // one rule per glyph. Each glyph records what the emitter needs to rebuild its modifier pose.
    // Facts about the tag a writer actually emitted, recorded at write time. The animation pass used
    // to recover them by scanning the generated markup again (a text search for a stroke declaration,
    // for `position:absolute`); recording them here keeps one source of truth and removes the scan.
    struct TagInfo {
      std::string tagName = {};
      // The tag's style already carries `position:absolute`.
      bool inlineAbsolute = false;
      // Authored width of the glyph's real `-webkit-text-stroke`; -1 when the tag has none. The
      // faux-bold emulation writes a `currentColor` stroke, which is not the authored outline and is
      // deliberately not recorded here.
      float textStrokeWidth = -1.0f;
      // True when the first stage of the authored filter chain that CSS cannot animate appears before
      // any stage that can. The frame needs that order: the residual stage has to be applied first,
      // which only an inner wrapper can express.
      bool residualPrecedesAnimated = false;
      // True when the residual stages are split by an animatable one (residual before *and* after).
      // One inner or outer box can only put the whole group on one side, so such a chain is not
      // expressible; it stays on the outer route and is reported rather than silently reordered.
      bool residualChainSplit = false;
      // The tag's own style carries padding, so an `inset:0` child box would sit inside it and move
      // the content by the padding amount. Those hosts keep the outer route.
      bool hasPadding = false;
      // The tag lays out its own children (a flex container) or its content takes part in that flow,
      // so an extra `inset:0` box would become their parent and replace that layout. Such hosts keep
      // the outer route.
      bool isLayoutContainer = false;
      bool hasDashes = false;
      bool hasTrimWindow = false;
      // The tag is the outline inside an outside-stroke <clipPath>. Its `d` is rebuilt per frame
      // from the shape's geometry channels, surrounded by the animated padded bounds, so
      // `strokeClipPad` is the fixed stroke padding that grows those bounds.
      bool strokeClipOutside = false;
      float strokeClipPad = 0.0f;
    };
    std::unordered_map<std::string, TagInfo> tagFacts = {};

    struct RangeSelectorGlyph {
      const RangeSelector* selector = nullptr;
      const TextModifier* modifier = nullptr;
      const Text* ownerText = nullptr;
      size_t scope = 0;
      bool composed = false;
      float layoutY = 0.0f;
      size_t glyphIndex = 0;
      size_t totalGlyphs = 0;
      float glyphX = 0.0f;
      float glyphY = 0.0f;
      float pivotX = 0.0f;
      float fontSize = 0.0f;
      // The static selector factor of this glyph, so a modifier channel scales its own value by the
      // same amount the shaper baked into the static pose.
      float factor = 0.0f;
      // True when the glyph was registered because a TextModifier channel animates rather than a
      // RangeSelector channel: the frame then rebuilds the modifier pose from its own values.
      bool fromModifier = false;
      // Registered from the HTML span path: the frame emits `color` / `-webkit-text-stroke`
      // instead of SVG `fill` / `stroke`, and the glyph has no baked-in position of its own.
      bool htmlSpan = false;
      // The glyph's own fill colour (the text/layer fill). A modifier colour is blended into it by
      // the glyph's factor, so the frame has to reproduce that mix, not just paint the modifier.
      bool hasBaseFillColor = false;
      Color baseFillColor = {};
      // Same idea for the outline: a modifier's stroke colour / width blend into the text's own
      // stroke by the glyph factor, so the frame needs the untouched base values.
      bool hasBaseStrokeColor = false;
      Color baseStrokeColor = {};
      bool hasBaseStrokeWidth = false;
      float baseStrokeWidth = 0.0f;
      // The painter alphas the static tag carries outside the colour: `fill-opacity` is
      // `fill->alpha * colour.alpha` and `stroke-opacity` is `stroke->alpha * colour.alpha`, while a
      // modifier only modulates the colour. A frame that repaints the glyph has to keep the products.
      float baseFillAlpha = 1.0f;
      float baseStrokeAlpha = 1.0f;
      std::string id = {};
    };
    // Text -> the left/top the exported tag was placed at, so an animated `x` / `y` channel can
    // shift that anchor per frame instead of re-deriving the layout.
    std::unordered_map<const Node*, std::pair<float, float>> textOrigins = {};
    // LayerFilter -> id of the <feFlood> its colour lands on. Colour is a CSS property on that
    // element, while the filter's geometry attributes (dx, dy, stdDeviation) are not animatable.
    std::unordered_map<const Node*, std::string> filterFloodIds = {};
    // Gradient colour source -> id of the <linearGradient>/<radialGradient>/... element it paints
    // with. A gradient's coordinates are attributes, so the frame moves them with `transform`.
    std::unordered_map<const Node*, std::string> gradientIds = {};
    // Layer -> id of a filter def holding only the filters CSS cannot rewrite per frame (a blend, an
    // inner shadow, a colour matrix). The animated filter chain appends `url(#id)` after its
    // `blur()` / `drop-shadow()` functions so the static stages stay in the chain.
    std::unordered_map<const Node*, std::string> residualFilterIds = {};
    // DropShadowStyle -> id of the blurred sibling div that paints it. The div is a plain CSS box,
    // so offset / colour / spread animate as left, top, background-color, size and radius.
    std::unordered_map<const Node*, std::string> shadowStyleIds = {};
    // The box that div was emitted for, in layer-local coordinates, so a frame can recompute it.
    struct ShadowBox {
      float left = 0.0f;
      float top = 0.0f;
      float width = 0.0f;
      float height = 0.0f;
      bool hasRadius = false;
      std::array<float, 4> radii = {};
      bool radiusPercent = false;
    };
    std::unordered_map<const Node*, ShadowBox> shadowBoxes = {};
    // ColorStop -> id of the <stop> element it writes, so a colour channel can animate stop-color.
    std::unordered_map<const Node*, std::string> colorStopIds = {};
    std::unordered_set<const Text*> layoutAnimatedTexts = {};
    // Texts whose mixed-text layout channels the composed glyph route cannot carry, with the reason
    // the static writer found. It runs before any animation is compiled, so it records the fact on
    // the Text; the compiler turns it into a skip of only the animations that drive those channels,
    // leaving every other animation on the same Text in place.
    std::unordered_map<const Text*, std::string> unsupportedLayoutTexts = {};
    // (Animation, target) pairs already reported. One skipped contribution warns once even when
    // several of its bundles fail the same check.
    std::set<std::pair<const Animation*, const Node*>> reportedAnimationSkips = {};
    std::unordered_map<const Text*, std::vector<Point>> mixedTextPositions = {};
    std::unordered_set<const RangeSelector*> animatedRangeSelectors = {};
    // TextModifiers with an animated channel: every glyph the modifier reaches needs its own rule.
    std::unordered_set<const TextModifier*> animatedModifiers = {};
    std::vector<RangeSelectorGlyph> rangeSelectorGlyphs = {};

    struct Instance {
      const Composition* composition = nullptr;
      const Layer* slot = nullptr;
      size_t scope = 0;
      size_t parentScope = 0;
    };
    struct Tag {
      const Node* node = nullptr;
      size_t scope = 0;
      std::string id = {};
    };
    std::vector<Instance> instances = {};
    std::vector<Tag> tags = {};

    // Current Composition slot scope: 0 at document level, non-zero inside a slot. Move it through
    // AnimationScopeGuard so every exit path restores the previous value.
    size_t scope = 0;
    size_t nextScope = 1;

    void Reset() {
      *this = AnimationState{};
    }
  };
  AnimationState animation = {};

  // Makes a fresh Composition slot scope current for its lifetime and restores the previous one.
  class AnimationScopeGuard {
   public:
    AnimationScopeGuard(HTMLWriterContext& ctx, const Composition* composition, const Layer* slot)
        : _ctx(ctx), _parentScope(ctx.animation.scope) {
      size_t scope = _ctx.animation.nextScope++;
      _ctx.animation.instances.push_back({composition, slot, scope, _parentScope});
      _ctx.animation.scope = scope;
    }
    ~AnimationScopeGuard() {
      _ctx.animation.scope = _parentScope;
    }

    AnimationScopeGuard(const AnimationScopeGuard&) = delete;
    AnimationScopeGuard& operator=(const AnimationScopeGuard&) = delete;

   private:
    HTMLWriterContext& _ctx;
    size_t _parentScope = 0;
  };

  /**
   * Returns the DOM id for the next tag rendering an animated node, or an empty string when none
   * of the candidates is animated. The candidates are checked in order and the first one found in
   * animation.elementIds supplies the base id. One node can render into several tags (Repeater
   * copies, per-geometry SVG shapes, a Fill shared by shapes and text, every Text under one
   * TextBox), so the first tag gets the base id and later tags get "<base>__1", "<base>__2", and
   * so on, which keeps ids unique and lets the weaving pass reach every copy.
   *
   * Several candidates can be animated for the same tag (a shape, its Fill, its Stroke and its
   * TrimPath all paint one element). Only one id fits on the tag, so the id chosen above is
   * recorded for every animated candidate; the weaving pass resolves each animated node through
   * those records, which keeps the animations of the other candidates instead of dropping them.
   */
  std::string claimAnimatedDomId(std::initializer_list<const Node*> candidates) {
    return claimAnimatedDomId(std::vector<const Node*>(candidates));
  }

  // Same contract as the initializer-list form, for callers whose candidate list is built at run
  // time (a shape plus the RoundCorners that round it, for instance).
  std::string claimAnimatedDomId(const std::vector<const Node*>& candidates) {
    if (!animationsActive) {
      return {};
    }
    std::string id = {};
    for (auto* node : candidates) {
      if (node == nullptr) {
        continue;
      }
      auto it = animation.elementIds.find(node);
      if (it == animation.elementIds.end()) {
        continue;
      }
      if (id.empty()) {
        size_t index = animation.domIdUseCount[it->second]++;
        id = index == 0 ? it->second : it->second + "__" + std::to_string(index);
      }
      animation.tags.push_back({node, animation.scope, id});
    }
    return id;
  }

  std::string nextId(const std::string& prefix) {
    return prefix + std::to_string(_id++);
  }

  bool claimResourceName(const std::string& name) {
    return resourceClaimedNames.insert(name).second;
  }

 private:
  int _id = 0;
};

/**
 * Reports that one animation cannot drive one of its targets in CSS. Only that animation's
 * contribution to that target is dropped: another animation on the same target still exports its
 * own channels, and the rest of the document keeps its animations. The same animation/target pair
 * warns once, and later reports for it are silent.
 */
void ReportSkippedAnimationTarget(HTMLWriterContext& ctx, const Animation& animation,
                                  const Node& target, const std::string& reason);

/**
 * Reports that one shared mount cannot drive a target at all. Unlike a single animation being
 * skipped, every animation mounted on that timeline loses this target together, so the message must
 * not promise that the others stay.
 */
void ReportSkippedAnimationMount(HTMLWriterContext& ctx, const Animation& animation,
                                 const Node& target, const std::string& reason);

class RecursionGuard {
 public:
  explicit RecursionGuard(HTMLWriterContext* c) : _ctx(c) {
    _overflowed = _ctx->recursionDepth >= HTMLWriterContext::MAX_RECURSION_DEPTH;
    if (!_overflowed) {
      _ctx->recursionDepth++;
    }
  }
  ~RecursionGuard() {
    if (!_overflowed) {
      _ctx->recursionDepth--;
    }
  }
  RecursionGuard(const RecursionGuard&) = delete;
  RecursionGuard& operator=(const RecursionGuard&) = delete;

  bool overflowed() const {
    return _overflowed;
  }

 private:
  HTMLWriterContext* _ctx = nullptr;
  bool _overflowed = false;
};

// RAII guard for the three Repeater-related offset fields on HTMLWriterContext. writeLayer
// records them at construction and restores them at destruction, so any early return inside
// writeLayer after the fields have been mutated leaves the context with its original values
// rather than leaking the current layer's offsets to the next sibling layer's snapshot.
// The normal-flow consumers (writeRepeater, writeLayerInner's child loop) snapshot the values
// into locals on entry, so restoring the context after writeLayer returns is observationally
// neutral for them.
class RepeaterOffsetGuard {
 public:
  explicit RepeaterOffsetGuard(HTMLWriterContext* c)
      : _ctx(c), _originX(c->repeaterOriginOffsetX), _originY(c->repeaterOriginOffsetY),
        _childX(c->childLayerOffsetX), _childY(c->childLayerOffsetY),
        _savedChildX(c->savedChildLayerOffsetX), _savedChildY(c->savedChildLayerOffsetY) {
  }
  ~RepeaterOffsetGuard() {
    _ctx->repeaterOriginOffsetX = _originX;
    _ctx->repeaterOriginOffsetY = _originY;
    _ctx->childLayerOffsetX = _childX;
    _ctx->childLayerOffsetY = _childY;
    _ctx->savedChildLayerOffsetX = _savedChildX;
    _ctx->savedChildLayerOffsetY = _savedChildY;
  }
  RepeaterOffsetGuard(const RepeaterOffsetGuard&) = delete;
  RepeaterOffsetGuard& operator=(const RepeaterOffsetGuard&) = delete;

 private:
  HTMLWriterContext* _ctx = nullptr;
  float _originX = 0;
  float _originY = 0;
  float _childX = 0;
  float _childY = 0;
  float _savedChildX = 0;
  float _savedChildY = 0;
};

//==============================================================================
// HTMLWriter
//==============================================================================

struct RichTextSpan {
  const Text* text = nullptr;
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
};

// Line height that puts browser-rendered text on the same rows as PAGX's own layout: the single
// line box is shrunk onto PAGX's baseline row, a multi-line block keeps PAGX's line advance.
// Returns 0 when the family cannot be resolved (the caller then keeps the default line box).
// Width PAGX strokes a glyph with when it fakes bold (`-webkit-text-stroke-width` is the same total
// width, so it transfers one to one).
float FauxBoldStrokeWidth(float fontSize);

float TextLineHeightForCSS(const std::string& fontFamily, const std::string& fontStyle,
                           float fontSize, bool singleLine);

// PAGX's line box for a text block: `lineHeight` is the advance to emit and `baselineShift` the
// vertical offset that puts the browser's first baseline on PAGX's baseline row. A non-zero
// `authoredLineHeight` switches to the explicit-lineHeight branch, where PAGX drops the rounding
// ratio. Returns false when the family cannot be resolved.
bool TextBlockPlacement(const std::string& fontFamily, const std::string& fontStyle, float fontSize,
                        float authoredLineHeight, bool anchorToTop, float* lineHeight,
                        float* baselineShift);

class HTMLWriter {
 public:
  HTMLWriter(HTMLBuilder* defs, HTMLWriterContext* ctx, PAGXDocument* document)
      : _defs(defs), _ctx(ctx), _document(document) {
  }

  // `parentLayout` is the flex layout mode of the layer's immediate PAGX parent. It is used to
  // decide which axis is the main axis when deciding whether `flex="N"` should emit a CSS `flex`
  // declaration: PAGX disables flex growth on a child that declares an explicit main-axis size,
  // but CSS `flex: N` (shorthand for `flex: N 1 0%`) resets basis to 0 and would grow the child
  // regardless. Pass LayoutMode::None for root children or composition-owned layers that have no
  // PAGX parent flex container.
  void writeLayer(HTMLBuilder& out, const Layer* layer, float parentAlpha = 1.0f,
                  bool distributeAlpha = false, bool isFlexItem = false,
                  LayoutMode parentLayout = LayoutMode::None);

 private:
  friend struct ElementDispatchStateGuard;
  HTMLBuilder* _defs = nullptr;
  HTMLWriterContext* _ctx = nullptr;
  PAGXDocument* _document = nullptr;
  std::shared_ptr<LayerBuildResult> _buildResult = nullptr;

  struct GeoInfo {
    NodeType type = NodeType::Rectangle;
    const Element* element = nullptr;
    std::string modifiedPathData = {};
    // Padding of the nearest layout container (Layer / Group) that owns this element. Needed by
    // renderCSSDiv to decide whether the `inset:0` shortcut is safe: when the container has any
    // padding, a Rectangle with left=right=top=bottom=0 must shrink inside that padded content
    // box, which `inset:0` cannot express (CSS inset is relative to the parent's border box,
    // not its padding box). In that case we fall back to the absolute-pixel branch whose
    // left/top/width/height already reflect PAGX's padding-inset layout resolution.
    const Padding* parentPadding = nullptr;
  };

  struct PendingSVGDraw {
    std::vector<GeoInfo> geos = {};
    const Fill* fill = nullptr;
    const Stroke* stroke = nullptr;
    float alpha = 1.0f;
    const TrimPath* trim = nullptr;
  };
  std::vector<PendingSVGDraw> _pendingSVGDraws = {};
  bool _coalesceSVGDraws = false;
  void flushPendingSVGDraws(HTMLBuilder& out);
  void emitSVGContent(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                      const Stroke* stroke, float alpha, const TrimPath* trim, float x0, float y0,
                      float sw, float sh, bool fadePerDraw);

  struct ElementDispatchState {
    std::vector<GeoInfo> geos = {};
    const Fill* curFill = nullptr;
    const Stroke* curStroke = nullptr;
    bool hasTrim = false;
    const TrimPath* curTrim = nullptr;
    bool hasMerge = false;
    MergePathMode mergeMode = MergePathMode::Append;
    const TextPath* curTextPath = nullptr;
    const TextModifier* curTextModifier = nullptr;
  };

  struct LayerFilterStyleState {
    std::vector<std::pair<NodeType, const LayerStyle*>> belowStyles = {};
    std::vector<std::pair<NodeType, const LayerStyle*>> aboveStyles = {};
    std::vector<std::pair<std::string, std::string>> pendingSiblingShadows = {};
    bool useMirrorTile = false;
    float mirrorTileWidth = 0;
    float mirrorTileHeight = 0;
    bool suppressGroupOpacity = false;
  };

  struct LayerFilterPlan {
    std::string signature = {};
    tgfx::Rect runtimeBounds = {};
    Rect layoutBounds = {};
    float textureMargin = 0;
    bool useRuntimeBounds = false;
  };

  struct LayerLayoutStyle {
    std::string style = {};
    std::string scrollRectStyle = {};
    bool isFlexContainer = false;
    bool needScrollRectWrapper = false;
  };

  struct LayerContentState {
    const BakedTextureLayer* bakedTexture = nullptr;
    LayerFilterStyleState filterStyle = {};
    std::string scrollRectStyle = {};
    FontSignature fontSignature = {};
    float layerAlpha = 1.0f;
    float parentAlpha = 1.0f;
    bool distributeAlpha = false;
    bool childDistribute = false;
    bool fadeActive = false;
    bool isFlexContainer = false;
    bool needScrollRectWrapper = false;
    bool fontHoisted = false;
  };

  // Maps a PAGX Stroke's `align` attribute to a CSS `-webkit-text-stroke` width plus optional
  // `paint-order: stroke fill`, reproducing tgfx's Fill-then-Stroke layering across all text
  // emit paths (writeText, writeTextModifier, writeTextPath, TextBox rich-text / single-span).
  // Shared so TextBox span paths produce the same StrokeAlign mapping as plain Text paths;
  // otherwise a Stroke authored with align="Center" inside a TextBox would render with the
  // wider Outside geometry simply because it went through a different dispatcher.
  struct TextStrokeCss {
    float width = 0.0f;
    bool paintOrderStrokeFill = false;
  };
  static TextStrokeCss ResolveTextStrokeCss(float width, StrokeAlign align, bool hasFill);
  // For vertical-writing-mode TextBoxes, inserts a literal '\n' (which the HTML emit path
  // turns into `<br>`) before every glyph that tgfx placed into a new column. Without this,
  // Chromium re-runs its own line-break algorithm on the raw text and — lacking PAGX's UAX-14
  // punctuation-squash rules — picks different column boundaries (e.g. for `「你好」。「世界」`
  // in a 100x160 vertical box, tgfx packs the leading paren and closing punctuation onto
  // column 1 and the second `「世界」` onto column 2, while Chromium splits `「世界」` across
  // two columns).
  //
  // Color source conversions. `boxLeft`/`boxTop`/`boxWidth`/`boxHeight` describe the element
  // box (in the gradient source's coordinate space) that the CSS background will paint into.
  // They are used by linear-gradient to emulate PAGX's startPoint/endPoint semantics since
  // Builds the CSS style string for a single TextBox span (font, fill, stroke, faux styles).
  // Returns a semicolon-separated CSS property list (e.g. "font-size:12px;color:#FFF"). The
  // `prefix` parameter supplies any inline CSS that should precede the span-specific styles
  // (typically box-level properties like display/line-height inherited from the container).
  // The returned string is never empty — at minimum the font-family is emitted.
  std::string buildTextBoxSpanStyle(const Text* text, const Fill* fill, const Stroke* stroke,
                                    const std::string& prefix, float* strokeWidth = nullptr);

  // CSS linear-gradient's geometry is defined relative to the element's own box rather than
  // absolute coordinates. Pass zero/NaN sizes when the box is irrelevant (e.g. SVG fills).
  std::string colorToCSS(const ColorSource* src, float* outAlpha, float boxLeft = 0,
                         float boxTop = 0, float boxWidth = 0, float boxHeight = 0);
  std::string buildLinearGradientCSS(const LinearGradient* g, float boxLeft, float boxTop,
                                     float boxWidth, float boxHeight);
  std::string buildRadialGradientCSS(const RadialGradient* g, float boxLeft, float boxTop,
                                     float boxWidth, float boxHeight);
  std::string buildConicGradientCSS(const ConicGradient* g, float boxLeft, float boxTop,
                                    float boxWidth, float boxHeight);
  std::string buildDiamondGradientCSS(const DiamondGradient* g, float boxLeft, float boxTop,
                                      float boxWidth, float boxHeight);
  std::string colorToSVGFill(const ColorSource* src, float* outAlpha, float bboxX = 0,
                             float bboxY = 0, float bboxW = 0, float bboxH = 0);
  void writeSVGGradientDef(const ColorSource* src, const std::string& id, float bboxX = 0,
                           float bboxY = 0, float bboxW = 0, float bboxH = 0);
  // Like writeSVGGradientDef but writes into an arbitrary HTMLBuilder instead of _defs.
  // Use this when the gradient must live in the same SVG as the geometry that references it
  // (required for userSpaceOnUse coordinates to be resolved in the correct coordinate system).
  void writeSVGGradientDefInto(HTMLBuilder& builder, const ColorSource* src, const std::string& id,
                               float bboxX = 0, float bboxY = 0, float bboxW = 0, float bboxH = 0);

  // Rendering
  void emitFlexContainerStyle(std::string& style, const Layer* layer, bool isFlexItem);
  void emitBlendAndIsolation(std::string& style, const Layer* layer);
  void writeLayerContents(HTMLBuilder& out, const Layer* layer, float alpha, bool distribute,
                          LayerPlacement targetPlacement);
  // Emits only the layer's inner children (background contents, composition, child layers,
  // foreground contents) without opening an outer layer <div>. Extracted so the BlurFilter
  // mirror-tile emission path can replay the same inner DOM inside each of the 9 mirrored tiles.
  // Reads `childLayerOffsetX/Y` from the HTMLWriterContext; callers must set these before
  // invoking (writeLayer sets them from the Repeater offset state for each child iteration).
  void writeLayerInner(HTMLBuilder& out, const Layer* layer, float contentAlpha,
                       bool childDistribute, bool isFlexContainer);
  // `containerPadding` is the padding of the nearest layout container (Layer / Group) supplying
  // these elements. It propagates into each emitted GeoInfo so that stretch-style Rectangles
  // (left=right=top=bottom=0) can detect a padded parent and avoid the `inset:0` shortcut that
  // would otherwise paint into the full border box instead of the padded content box.
  void writeElements(HTMLBuilder& out, const std::vector<Element*>& elements, float alpha,
                     bool distribute, bool fadesChildren, LayerPlacement targetPlacement,
                     const Padding* containerPadding = nullptr);
  // Renders a TextBox that has inline child elements (Text, Fill, Stroke, Group) as a positioned
  // container with per-span CSS spans. The two TextBox emission paths are split out from
  // writeElements so the main dispatch loop stays focused on its state machine.
  void renderTextBoxWithSpans(HTMLBuilder& out, const TextBox* tb);
  // Renders a TextBox whose inline element list is empty but whose sibling Groups already
  // qualified as rich-text spans (collected during writeElements' pre-scan). The Group siblings
  // are emitted inside the TextBox container instead of as stand-alone DOM wrappers.
  void renderTextBoxAsRichText(HTMLBuilder& out, const TextBox* tb,
                               const std::vector<RichTextSpan>& richTextSpans);
  // Appends the group half of a TextBox container style: the transform (the TextBox's group matrix
  // plus any placement translate the caller already needs) and the node alpha. Shared by both
  // TextBox emission paths so they cannot drift apart.
  void appendTextBoxContainerStyle(std::string& style, const TextBox* tb,
                                   const std::string& extraTransform);
  // Flattens a Group's elements into inline geometry and painters. Saves the current
  // fill/stroke/trim/merge/textPath/textModifier state at entry and restores it on exit, so
  // the Group defines its own element scope. The `state` parameter is mutated during traversal
  // (geos accumulated, fill/stroke updated) and restored to saved values before returning.
  // `hasUpcomingRepeater` indicates whether a Repeater element follows this Group in its parent,
  // affecting how geos are batched. `curTextBox` propagates the enclosing TextBox context for
  // inline text elements.
  // `enclosingPainters` are the Fill/Stroke declared after this Group in its parent element list.
  // An animated pure-geometry child Group is painted by them, so they are forwarded when the child
  // needs its own DOM wrapper and can no longer propagate its geometry to the parent.
  void flattenGroup(HTMLBuilder& out, const Group* group, float alpha, bool distribute,
                    LayerPlacement targetPlacement, bool hasUpcomingRepeater,
                    const TextBox* curTextBox, ElementDispatchState& state,
                    const std::vector<Element*>* enclosingPainters = nullptr);
  // Appends an SVG <filter> definition that composites the layer's pre-rendered backdrop with its
  // own pixels using feComposite arithmetic (k1=0, k2=1, k3=1, k4=-1), yielding PlusDarker
  // semantics: clamp(Sc + Dc - 1, 0, 1). Called once per plusDarker layer at the point the
  // layer's <div> is emitted.
  void emitPlusDarkerFilterDef(const PlusDarkerBackdrop& backdrop);
  std::string emitDropShadowFilterDef(const std::vector<const DropShadowStyle*>& dropShadows);
  std::string emitInnerShadowFilterDef(const InnerShadowStyle* is);
  void renderGeo(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                 const Stroke* stroke, float alpha, bool hasTrim, const TrimPath* trim,
                 bool hasMerge, MergePathMode mergeMode = MergePathMode::Append);
  bool canCSS(const std::vector<GeoInfo>& geos, const Fill* fill, const Stroke* stroke,
              bool hasTrim, bool hasMerge);
  void renderCSSDiv(HTMLBuilder& out, const GeoInfo& geo, const Fill* fill, float alpha,
                    BlendMode painterBlend);
  void renderDiamondCanvas(HTMLBuilder& out, const GeoInfo& geo, const Fill* fill, float alpha,
                           BlendMode painterBlend);
  void renderConicCanvas(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                         float alpha, BlendMode painterBlend);
  void renderImagePatternCanvas(HTMLBuilder& out, const GeoInfo& geo, const Fill* fill, float alpha,
                                BlendMode painterBlend);
  void renderSVG(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                 const Stroke* stroke, float alpha, BlendMode painterBlend,
                 const TrimPath* trim = nullptr, MergePathMode mergeMode = MergePathMode::Append);
  void renderSVGConicStroke(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                            const Stroke* stroke, float alpha, BlendMode painterBlend,
                            const TrimPath* trim);
  void emitStrokeClipDefs(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Stroke* stroke,
                          const std::string& clipId, float x0, float y0, float sw, float sh);
  static std::string GeoToSVGPathData(const GeoInfo& geo);
  void writeText(HTMLBuilder& out, const Text* text, const Fill* fill, const Stroke* stroke,
                 const TextBox* tb, float alpha);
  void writeTextModifier(HTMLBuilder& out, const std::vector<GeoInfo>& geos,
                         const TextModifier* modifier, const Fill* fill, const Stroke* stroke,
                         const TextBox* tb, float alpha);
  void writeTextPath(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const TextPath* textPath,
                     const Fill* fill, const Stroke* stroke, const TextBox* tb, float alpha);
  // Renders a Text node from its embedded GlyphRuns using generated WOFF2 glyphs. Prefer the
  // normal CSS span path when text semantics/layout must stay browser-native.
  void writeEmbeddedShapeGlyphs(HTMLBuilder& out, const Text* text, const Fill* fill,
                                const Stroke* stroke, float alpha);
  // WOFF2 path: renders embedded glyph runs as <span> elements referencing generated @font-face
  // WOFF2 fonts, using PUA Unicode characters.
  void writeEmbeddedShapeGlyphsAsFont(HTMLBuilder& out, const Text* text, const Fill* fill,
                                      const Stroke* stroke, float alpha);
  // Marks `text` as the semantic host of its PUA glyph group, exactly once per Text node.
  // Subsequent marks — a second glyph span of the same Text, or a second paint of the same Text
  // in another placement pass — become part markers, which the importer skips.
  void emitTextHostMarker(HTMLBuilder& out, const Text* text);
  // `parentMatrix` is the accumulated transform of any enclosing Groups that were flattened
  // into the current element stream (writeElements inlines flattened-Group geometry via
  // TransformPathDataToSVG but emits nested Groups by recursing into writeGroup). For Groups
  // reached from Layer contents or Composition roots the caller passes identity; when a flattened
  // outer Group encounters an inner Group it must pass the outer Group's matrix so the inner
  // Group's CSS transform stacks on top, since the inner Group's renderPosition is expressed in
  // the outer Group's local space (not the enclosing Layer's).
  void writeGroup(HTMLBuilder& out, const Group* group, float alpha, bool distribute,
                  const Matrix& parentMatrix = {},
                  const std::vector<Element*>* propagatedPainters = nullptr);
  void writeRepeater(HTMLBuilder& out, const Repeater* rep, const std::vector<GeoInfo>& geos,
                     const Fill* fill, const Stroke* stroke, float alpha,
                     const TrimPath* trim = nullptr, bool applyCopyAlphaDecay = true);
  void writeComposition(HTMLBuilder& out, const Composition* comp, float alpha = 1.0f,
                        bool distribute = false);
  void paintGeos(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                 const Stroke* stroke, const TextBox* textBox, float alpha, bool hasTrim,
                 const TrimPath* curTrim, bool hasMerge, MergePathMode mergeMode);
  void applyTrimAttrs(HTMLBuilder& builder, const TrimPath* trim);
  void applyTrimAttrsContinuous(HTMLBuilder& builder, const TrimPath* trim,
                                const std::vector<float>& pathLengths, float totalLength,
                                size_t geoIndex);
  bool isContinuousTrimVisible(const TrimPath* trim, const std::vector<float>& pathLengths,
                               float totalLength, size_t geoIndex);
  float computeGeoPathLength(const GeoInfo& geo);

  // Filter defs
  std::string writeFilterDefs(const std::vector<LayerFilter*>& filters, const Layer* layer);
  static bool NeedsSVGFilter(const std::vector<LayerFilter*>& filters);
  LayerFilterPlan buildFilterPlan(const std::vector<LayerFilter*>& filters, const Layer* layer,
                                  bool hasEffectiveTexture);
  void writeFilterRegion(const LayerFilterPlan& plan);
  // Lazily builds the tgfx layer tree used to obtain authoritative filter-chain output bounds.
  const LayerBuildResult& ensureBuildResult();

  // Applies LayerStyle and LayerFilter CSS/SVG definitions to the layer's outer style and returns
  // the deferred elements that must be emitted around the layer contents.
  void applyLayerStylesAndFilters(const Layer* layer, const BakedTextureLayer* bakedTexture,
                                  float layerAlpha, bool* childDistribute, std::string* style,
                                  LayerFilterStyleState* state);

  // Builds the layer's positioning, flex, transform and scrollRect styles. Effects and content are
  // emitted separately so this layout contract does not depend on the shape of the rendered subtree.
  LayerLayoutStyle buildLayerLayoutStyle(const Layer* layer, const BakedTextureLayer* bakedTexture,
                                         bool isFlexItem, LayoutMode parentLayout);

  // Emits the effect layers and actual subtree after writeLayer has opened the outer element.
  // Scroll and mirror wrappers are owned here so content never reinterprets layer layout state.
  void writeLayerContent(HTMLBuilder& out, const Layer* layer, LayerContentState state);

  // Returns true when the layer is a candidate for the 3x3 mirror-tile DOM emission path used
  // to approximate BlurFilter.tileMode=Mirror in HTML. The path requires a single BlurFilter
  // with tileMode=Mirror and no LayerStyles (drop shadows / inner shadows / backdrop blurs) on
  // the same layer, because those would interact non-trivially with the duplicated subtree.
  static bool NeedsMirrorTiling(const Layer* layer);

  // Mask/clip defs
  std::string writeMaskCSS(const Layer* mask, MaskType type);
  std::string writeClipDef(const Layer* mask);
  // Emits an inline SVG <mask> for an Alpha / Luminance mask whose geometry is animated. The mask
  // content stays a live SVG subtree, so the weaving pass can animate the path data with CSS
  // instead of freezing a rasterized mask and clipping it with a polygon.
  std::string writeAnimatedMaskDef(const Layer* mask, MaskType type);
  void warnOmittedMaskTextureFilter(const Layer* mask);
  void writeClipContent(HTMLBuilder& out, const Layer* layer, const Matrix& parent);

  // Two-pass mask geometry walk. writeMaskCSS emits a self-contained SVG whose viewBox must
  // start at the origin (the HTML importer folds a non-zero viewBox origin into a content
  // matrix that is then cancelled when composed with the mask layer's own matrix), so the
  // full bounds have to be known before the <svg> open tag is written. collectMaskBounds
  // gathers those bounds; writeMaskGeometry then re-walks the tree with the origin shift
  // folded into the root matrix.
  void collectMaskBounds(const Layer* layer, const Matrix& parent, float& minX, float& minY,
                         float& maxX, float& maxY);
  void writeMaskGeometry(HTMLBuilder& out, const Layer* layer, const Matrix& parent, MaskType type,
                         float inheritedAlpha, int& gradientIndex);
  // Shared element walk for writeMaskGeometry: emits one SVG shape per geometry element and
  // recurses into Group containers with their matrix folded in. `inheritedFillAttr` /
  // `inheritedFillOpacity` describe the paint of the enclosing element list and cover shapes that
  // no Fill in their own list provides.
  void writeMaskElements(HTMLBuilder& out, const std::vector<Element*>& elements,
                         const Matrix& combined, MaskType type, float inheritedAlpha,
                         float inheritedFillOpacity, const std::string& inheritedFillAttr,
                         int& gradientIndex, int depth);
  static void ExpandElementBounds(const Element* element, const Matrix& combined, float& minX,
                                  float& minY, float& maxX, float& maxY, int depth);

  // SVG fill/stroke attributes
  void applySVGFill(HTMLBuilder& out, const Fill* fill, float bboxX = 0, float bboxY = 0,
                    float bboxW = 0, float bboxH = 0, bool emitFillRule = true);
  void applySVGStroke(HTMLBuilder& out, const Stroke* stroke, float pathLength = 0.0f);

  // Returns the ID for a path definition in the global <defs>. If the d-string was already
  // defined, returns the existing ID. Otherwise, emits a bare <path id="id" d="d"/> (no
  // fill/stroke) into _defs and caches the mapping. The caller applies fill/stroke on the
  // <use> element that references this definition.
  std::string getOrCreatePathDef(const std::string& d);

  // Filter dedup helpers. Signatures are built by each emission site (writeFilterDefs,
  // DropShadowStyle, InnerShadowStyle variants) from the filter parameters and a site-specific
  // prefix. On cache hit, callers skip emission and reuse the cached id.
  std::string lookupFilterId(const std::string& signature) const;
  void registerFilterId(const std::string& signature, const std::string& id);

  // Computes the axis-aligned bounding box of a geo list expanded by `pad` on every side. When
  // `useModifiedPathData` is true, entries with non-empty `modifiedPathData` use the bounds of
  // that modified path; otherwise the entry always falls through to the 4-type switch over the
  // element's own render position and size (Rectangle / Ellipse / Path / Polystar). Returns
  // true with outX / outY / outW / outH set when the resulting box has positive area; returns
  // false when no geo contributed usable bounds (callers should skip emission).
  // How far a stroke paints beyond the geometry it outlines. A centered stroke paints half its
  // width on each side, an outside stroke paints its full width, and an inside stroke stays inside
  // the geometry. The layer box and every SVG viewBox use this same value so they stay consistent.
  static float StrokeExtentPad(const Stroke* stroke);

  static bool ComputeGeosBoundingBox(const std::vector<GeoInfo>& geos, float pad,
                                     bool useModifiedPathData, float& outX, float& outY,
                                     float& outW, float& outH);
  static void ExpandStrokePaddedExtent(const std::vector<Element*>& elems, const Matrix& parentMat,
                                       float& maxRight, float& maxBottom);
};

}  // namespace pagx
