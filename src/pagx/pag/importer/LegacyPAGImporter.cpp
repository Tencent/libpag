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
//  or required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the license for the specific language governing permissions and
//  limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/LegacyPAGImporter.h"
#include <unordered_map>
#include "base/utils/Interpolate.h"
#include "base/utils/MathUtil.h"
#include "pag/file.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/BrightnessContrastFilter.h"
#include "pagx/nodes/BulgeFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/CornerPinFilter.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/DisplacementMapFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/GlowFilter.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/HueSaturationFilter.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LevelsIndividualFilter.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MaskPath.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/MosaicFilter.h"
#include "pagx/nodes/MotionTileFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialBlurFilter.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/StrokeLayerStyle.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/pag/SequenceCodec.h"
#include "pagx/types/ColorSpace.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathMeasure.h"

namespace pagx {
// Keyframe migration (P3-5): implemented in KeyframeConverter.cpp.
void MigrateTextModifierAnimation(pag::TextAnimator* animator, float frameRate,
                                  PAGXDocument* document, AnimationObject* object);
void MigrateRangeSelectorAnimation(pag::TextRangeSelector* legacy, float frameRate,
                                   PAGXDocument* document, AnimationObject* object);
void MigrateTransform2DAnimation(pag::Transform2D* transform, float frameRate,
                                 PAGXDocument* document, AnimationObject* object);
void MigrateLayerOpacityAnimation(pag::Transform2D* transform, float frameRate,
                                  PAGXDocument* document, AnimationObject* object);
void MigrateLayerVisibility(pag::Layer* legacyLayer, PAGXDocument* document,
                            AnimationObject* object);
void MigrateGroupTransformAnimation(pag::ShapeTransform* transform, float frameRate,
                                    PAGXDocument* document, AnimationObject* object);
void MigrateShapeElementAnimation(pag::ShapeElement* element, float frameRate,
                                  PAGXDocument* document, AnimationObject* object,
                                  AnimationObject* colorObject);
void MigrateGlowEffectAnimation(pag::GlowEffect* effect, float frameRate, PAGXDocument* document,
                                AnimationObject* object);
void MigrateFastBlurEffectAnimation(pag::FastBlurEffect* effect, float frameRate,
                                    PAGXDocument* document, AnimationObject* object);
void MigrateMosaicEffectAnimation(pag::MosaicEffect* effect, float frameRate,
                                  PAGXDocument* document, AnimationObject* object);
void MigrateRadialBlurEffectAnimation(pag::RadialBlurEffect* effect, float frameRate,
                                      PAGXDocument* document, AnimationObject* object);
void MigrateCornerPinEffectAnimation(pag::CornerPinEffect* effect, float frameRate,
                                     PAGXDocument* document, AnimationObject* object);
void MigrateBulgeEffectAnimation(pag::BulgeEffect* effect, float frameRate, PAGXDocument* document,
                                 AnimationObject* object);
void MigrateMotionTileEffectAnimation(pag::MotionTileEffect* effect, float frameRate,
                                      PAGXDocument* document, AnimationObject* object);
void MigrateLevelsIndividualEffectAnimation(pag::LevelsIndividualEffect* effect, float frameRate,
                                            PAGXDocument* document, AnimationObject* object);
void MigrateBrightnessContrastEffectAnimation(pag::BrightnessContrastEffect* effect,
                                              float frameRate, PAGXDocument* document,
                                              AnimationObject* object);
void MigrateDisplacementMapEffectAnimation(pag::DisplacementMapEffect* effect, float frameRate,
                                           PAGXDocument* document, AnimationObject* object);
void MigrateHueSaturationEffectAnimation(pag::HueSaturationEffect* effect, float frameRate,
                                         PAGXDocument* document, AnimationObject* object);
void MigrateGradientOverlayStyleAnimation(pag::GradientOverlayStyle* style, float frameRate,
                                          PAGXDocument* document, AnimationObject* object);
void MigrateDropShadowStyleAnimation(pag::DropShadowStyle* style, float frameRate,
                                     PAGXDocument* document, AnimationObject* object);
void MigrateOuterGlowStyleAnimation(pag::OuterGlowStyle* style, float frameRate,
                                    PAGXDocument* document, AnimationObject* object);
void MigrateStrokeStyleAnimation(pag::StrokeStyle* style, float frameRate, PAGXDocument* document,
                                 AnimationObject* object);
PathData* ConvertLegacyPathData(PAGXDocument* document, const pag::PathData& legacyData,
                                const std::string& id = "");
void MigratePathDataChannel(pag::Property<pag::PathHandle>* legacy, const std::string& channelName,
                            const std::string& idPrefix, PAGXDocument* document,
                            AnimationObject* object);
void MigrateMaskExpansionAnimation(pag::Property<float>* expansion, PAGXDocument* document,
                                   AnimationObject* object);

namespace {

// Deterministic target id for a converted layer: legacy layers have no string ids, so the
// importer assigns pag-legacy-N and the RetainedIdTable restores it after the binary hop.
std::string LegacyLayerTargetId(pag::Layer* legacyLayer) {
  return "pag-legacy-" + std::to_string(legacyLayer->uniqueID);
}

std::string LegacyCompositionAnimationId(pag::VectorComposition* legacy) {
  return "pag-legacy-anim-" + std::to_string(legacy->uniqueID);
}

// Conversion state shared across the tree walk.
struct ConvertState {
  PAGXDocument* document = nullptr;
  pag::File* file = nullptr;
  std::vector<PAGExportIssue>* issues = nullptr;
  // Every legacy composition gets exactly one converted Composition node; layers reference it
  // through this map so shared compositions convert once.
  std::unordered_map<const pag::Composition*, Composition*> compositionNodes = {};
  // Per-composition animation nodes for migrated keyframes (P3-5).
  std::unordered_map<const pag::VectorComposition*, Animation*> compositionAnimations = {};
  int layerIdCounter = 0;
  // Set when any converted channel carries keyframes (P3-5 extends this); until then it stays
  // false and the root animation fallback is unconditional for files with duration.
  bool hasKeyframes = false;
  // Editable mapping (spec 7.2): converted text/image nodes keyed by their legacy layers, so
  // the editable index lists resolve onto the migrated nodes after the tree walk. Each entry
  // records the composition the layer lives in — DataBinds must attach to that composition so
  // the runtime scope check finds the target in the same binding.
  struct ConvertedTextEntry {
    pag::TextLayer* legacy = nullptr;
    Text* node = nullptr;
    Composition* composition = nullptr;
  };
  struct ConvertedImageEntry {
    pag::ImageLayer* legacy = nullptr;
    ImagePattern* node = nullptr;
    Composition* composition = nullptr;
  };
  // Shape-group conversion state: every converted Group gets a targetable id, and the current
  // composition's animation (plus its frame rate) receives the group's animated transform
  // channels.
  int groupIdCounter = 0;
  int elementIdCounter = 0;
  Animation* currentAnimation = nullptr;
  float currentFrameRate = 30.0f;
  std::vector<ConvertedTextEntry> convertedTexts = {};
  std::vector<ConvertedImageEntry> convertedImages = {};
  Composition* currentComposition = nullptr;
  int textIdCounter = 0;
  int imageIdCounter = 0;
  // Shape elements with animated paths get targetable ids (the Path node carries the "data"
  // channel, spec 6.1) drawn from this deterministic counter.
  int shapePathIdCounter = 0;
  // Displacement map references waiting for the map layer's node to convert (resolved in the
  // composition post-pass, like the track mattes).
  std::vector<std::pair<DisplacementMapFilter*, pag::Layer*>> pendingDisplacementMaps = {};

  void warn(PAGExportWarning code, const std::string& message) {
    if (issues == nullptr) {
      return;
    }
    PAGExportIssue issue = {};
    issue.code = code;
    issue.message = message;
    issues->push_back(issue);
  }
};

// Reads the property's value at the layer's content start frame. Animated properties take
// their first-frame value in the skeleton (P3-5 migrates the keyframes themselves); the
// caller reports that through an issue when animatable() is true.
template <typename T>
T PropertyValueAtStart(pag::Property<T>* property, pag::Frame startFrame, bool* animated) {
  if (animated != nullptr) {
    *animated = property != nullptr && property->animatable();
  }
  if (property == nullptr) {
    return {};
  }
  if (property->animatable()) {
    return property->getValueAt(startFrame);
  }
  return property->value;
}

// Copies a legacy PathData (verbs + points) into a freshly created PAGX PathData node.
PathData* ConvertPathData(ConvertState* state, const pag::PathData& legacyData) {
  return ConvertLegacyPathData(state->document, legacyData);
}

// Converts one legacy color (0-255 components) to the PAGX Color (0-1 floats).
Color ConvertColor(const pag::Color& color) {
  return {color.red / 255.0f, color.green / 255.0f, color.blue / 255.0f, 1.0f, ColorSpace::SRGB};
}

// Converts a legacy layer blend mode to the PAGX equivalent. The first sixteen values share
// the legacy order; the legacy Add mode maps to PlusLighter (linear dodge, matching
// TGFXCast.cpp).
SelectorUnit ConvertSelectorUnit(pag::TextRangeSelectorUnits units) {
  return units == pag::TextRangeSelectorUnits::Index ? SelectorUnit::Index
                                                     : SelectorUnit::Percentage;
}

SelectorShape ConvertSelectorShape(pag::TextRangeSelectorShape shape) {
  switch (shape) {
    case pag::TextRangeSelectorShape::RampUp:
      return SelectorShape::RampUp;
    case pag::TextRangeSelectorShape::RampDown:
      return SelectorShape::RampDown;
    case pag::TextRangeSelectorShape::Triangle:
      return SelectorShape::Triangle;
    case pag::TextRangeSelectorShape::Round:
      return SelectorShape::Round;
    case pag::TextRangeSelectorShape::Smooth:
      return SelectorShape::Smooth;
    case pag::TextRangeSelectorShape::Square:
    default:
      return SelectorShape::Square;
  }
}

SelectorMode ConvertSelectorMode(pag::TextSelectorMode mode) {
  switch (mode) {
    case pag::TextSelectorMode::Subtract:
      return SelectorMode::Subtract;
    case pag::TextSelectorMode::Intersect:
      return SelectorMode::Intersect;
    case pag::TextSelectorMode::Min:
      return SelectorMode::Min;
    case pag::TextSelectorMode::Max:
      return SelectorMode::Max;
    case pag::TextSelectorMode::Difference:
      return SelectorMode::Difference;
    case pag::TextSelectorMode::Add:
    case pag::TextSelectorMode::None:
    default:
      return SelectorMode::Add;
  }
}

TextAlign ConvertJustification(pag::ParagraphJustification justification);
TextAlignLast ConvertJustificationLast(pag::ParagraphJustification justification);

using SourceTextDocuments = std::vector<std::pair<pag::Frame, const pag::TextDocument*>>;

template <typename T>
static void AddSourceTextHoldChannel(PAGXDocument* document, AnimationObject* object,
                                     const char* name, const std::vector<pag::Frame>& times,
                                     const std::vector<T>& values) {
  bool changes = false;
  for (size_t i = 1; i < values.size(); i++) {
    if (!(values[i] == values[0])) {
      changes = true;
      break;
    }
  }
  if (!changes) {
    return;
  }
  auto* channel = document->makeNode<TypedChannel<T>>();
  channel->name = name;
  for (size_t i = 0; i < values.size(); i++) {
    Keyframe<T> keyframe = {};
    keyframe.time = times[i];
    keyframe.value = values[i];
    keyframe.interpolation = KeyframeInterpolationType::Hold;
    channel->keyframes.push_back(keyframe);
  }
  object->channels.push_back(channel);
}

template <typename T>
static void AddSourceTextFieldChannel(PAGXDocument* document, AnimationObject* object,
                                      const char* name, const SourceTextDocuments& documents,
                                      T pag::TextDocument::*field) {
  std::vector<pag::Frame> times = {};
  std::vector<T> values = {};
  for (const auto& entry : documents) {
    times.push_back(entry.first);
    values.push_back(entry.second->*field);
  }
  AddSourceTextHoldChannel(document, object, name, times, values);
}

static float LegacyLineHeight(const pag::TextDocument* textDocument) {
  return textDocument->leading == 0 ? roundf(textDocument->fontSize * 1.2f) : textDocument->leading;
}

// Legacy sourceText keyframes swap whole TextDocuments (AE source text is always Hold): each
// keyframe shows its startValue until its endTime, and the last keyframe's endValue holds after
// it. The document fields that change across the keyframes migrate as Hold channels on the Text
// (shaping fields and baselineShift) and on its TextBox (line height, alignment and direction). Legacy
// keyframe times are composition-absolute, so they carry over without a layer offset.
static void MigrateSourceTextAnimation(ConvertState* state, pag::TextLayer* legacyText, Text* text,
                                       TextBox* textBox) {
  if (state->currentAnimation == nullptr || legacyText->sourceText == nullptr ||
      !legacyText->sourceText->animatable()) {
    return;
  }
  auto* animatable =
      static_cast<pag::AnimatableProperty<pag::TextDocumentHandle>*>(legacyText->sourceText);
  if (animatable->keyframes.empty()) {
    return;
  }
  SourceTextDocuments documents = {};
  for (auto* keyframe : animatable->keyframes) {
    documents.emplace_back(keyframe->startTime, keyframe->startValue.get());
  }
  auto* lastKeyframe = animatable->keyframes.back();
  documents.emplace_back(lastKeyframe->endTime, lastKeyframe->endValue.get());
  auto* document = state->document;
  auto* textObject = document->makeNode<AnimationObject>();
  textObject->target = text->id;
  AddSourceTextFieldChannel(document, textObject, "text", documents, &pag::TextDocument::text);
  AddSourceTextFieldChannel(document, textObject, "fontFamily", documents,
                            &pag::TextDocument::fontFamily);
  AddSourceTextFieldChannel(document, textObject, "fontStyle", documents,
                            &pag::TextDocument::fontStyle);
  AddSourceTextFieldChannel(document, textObject, "fontSize", documents,
                            &pag::TextDocument::fontSize);
  AddSourceTextFieldChannel(document, textObject, "tracking", documents,
                            &pag::TextDocument::tracking);
  AddSourceTextFieldChannel(document, textObject, "baselineShift", documents,
                            &pag::TextDocument::baselineShift);
  AddSourceTextFieldChannel(document, textObject, "fauxBold", documents,
                            &pag::TextDocument::fauxBold);
  AddSourceTextFieldChannel(document, textObject, "fauxItalic", documents,
                            &pag::TextDocument::fauxItalic);
  // The first baseline is stored box-relative in PAGX (the legacy document keeps it in layer
  // space), so convert it per keyframe; the box size can change between documents.
  if (!documents.empty() && documents.front().second->boxText) {
    std::vector<pag::Frame> baselineTimes = {};
    std::vector<float> firstBaseLines = {};
    for (const auto& entry : documents) {
      auto* entryDocument = entry.second;
      baselineTimes.push_back(entry.first);
      if (entryDocument->direction == pag::TextDirection::Vertical) {
        firstBaseLines.push_back(entryDocument->boxTextPos.x + entryDocument->boxTextSize.x -
                                 entryDocument->firstBaseLine);
      } else {
        firstBaseLines.push_back(entryDocument->firstBaseLine - entryDocument->boxTextPos.y);
      }
    }
    AddSourceTextHoldChannel(document, textObject, "firstBaseLine", baselineTimes, firstBaseLines);
  }
  if (!textObject->channels.empty()) {
    state->currentAnimation->objects.push_back(textObject);
  }
  std::vector<pag::Frame> times = {};
  std::vector<float> lineHeights = {};
  std::vector<int> textAligns = {};
  std::vector<int> writingModes = {};
  bool paintChanges = false;
  const auto* first = documents.front().second;
  for (const auto& entry : documents) {
    times.push_back(entry.first);
    lineHeights.push_back(LegacyLineHeight(entry.second));
    textAligns.push_back(static_cast<int>(ConvertJustification(entry.second->justification)));
    writingModes.push_back(static_cast<int>(entry.second->direction == pag::TextDirection::Vertical
                                                ? WritingMode::Vertical
                                                : WritingMode::Horizontal));
    paintChanges = paintChanges || !(entry.second->fillColor == first->fillColor) ||
                   !(entry.second->strokeColor == first->strokeColor) ||
                   entry.second->strokeWidth != first->strokeWidth ||
                   entry.second->applyFill != first->applyFill ||
                   entry.second->applyStroke != first->applyStroke;
  }
  if (paintChanges) {
    state->warn(PAGExportWarning::UnsupportedColorSource,
                "animated source text paint approximated as static");
  }
  auto* boxObject = document->makeNode<AnimationObject>();
  boxObject->target = textBox->id;
  AddSourceTextHoldChannel(document, boxObject, "lineHeight", times, lineHeights);
  AddSourceTextHoldChannel(document, boxObject, "textAlign", times, textAligns);
  AddSourceTextHoldChannel(document, boxObject, "writingMode", times, writingModes);
  if (!boxObject->channels.empty()) {
    state->currentAnimation->objects.push_back(boxObject);
  }
}

// Legacy text animators (AE per-character animation) migrate as TextModifier elements (spec
// 6.5.3): one modifier per animator, its RangeSelectors as child selector nodes. The modifier
// sits after the Text element and before the painters, so tgfx applies it to the accumulated
// glyphs before the fill/stroke painters capture them. Unsupported capabilities (tracking,
// wiggly selectors, non-character basedOn) warn and drop; the legacy renderer itself ignores
// smoothness, so it is not migrated either.
static void MigrateTextAnimators(ConvertState* state, pag::TextLayer* legacyText,
                                 TextBox* textBox) {
  auto startFrame = legacyText->startTime;
  auto frameRate = state->currentFrameRate;
  auto baseId = LegacyLayerTargetId(legacyText) + "-animator-";
  auto textDocument = legacyText->getTextDocument();
  // The tracking widens each line; the justification keeps the line's fixed edge where the
  // legacy CalculateOffsetByJustification puts it (right = -length, center = -length/2, left = 0).
  float justifyFactor = 0.0f;
  if (textDocument != nullptr) {
    switch (textDocument->justification) {
      case pag::ParagraphJustification::RightJustify:
        justifyFactor = -1.0f;
        break;
      case pag::ParagraphJustification::LeftJustify:
        justifyFactor = 0.0f;
        break;
      default:
        justifyFactor = -0.5f;
        break;
    }
  }
  for (size_t animatorIndex = 0; animatorIndex < legacyText->animators.size(); animatorIndex++) {
    auto* animator = legacyText->animators[animatorIndex];
    auto* modifier =
        state->document->makeNode<TextModifier>(baseId + std::to_string(animatorIndex));
    auto* typo = animator->typographyProperties;
    if (typo != nullptr) {
      if (typo->trackingAmount != nullptr) {
        // The legacy tracking type splits the amount around the glyph: BeforeAndAfter halves it
        // onto both sides, Before / After put all of it on one side.
        auto trackingAmount = PropertyValueAtStart(typo->trackingAmount, startFrame, nullptr);
        auto trackingType = pag::TextAnimatorTrackingType::BeforeAndAfter;
        if (typo->trackingType != nullptr) {
          if (typo->trackingType->animatable()) {
            state->warn(PAGExportWarning::UnsupportedColorSource,
                        "animated animator trackingType approximated as static");
          }
          trackingType = PropertyValueAtStart(typo->trackingType, startFrame, nullptr);
        }
        switch (trackingType) {
          case pag::TextAnimatorTrackingType::Before:
            modifier->trackingBefore = trackingAmount;
            modifier->trackingAfter = 0.0f;
            break;
          case pag::TextAnimatorTrackingType::After:
            modifier->trackingBefore = 0.0f;
            modifier->trackingAfter = trackingAmount;
            break;
          default:
            modifier->trackingBefore = trackingAmount * 0.5f;
            modifier->trackingAfter = trackingAmount * 0.5f;
            break;
        }
        modifier->trackingJustify = justifyFactor;
      }
      if (typo->position != nullptr) {
        auto position = PropertyValueAtStart(typo->position, startFrame, nullptr);
        modifier->position = {position.x, position.y};
      }
      if (typo->scale != nullptr) {
        auto scale = PropertyValueAtStart(typo->scale, startFrame, nullptr);
        modifier->scale = {scale.x, scale.y};
      }
      if (typo->rotation != nullptr) {
        modifier->rotation = PropertyValueAtStart(typo->rotation, startFrame, nullptr);
      }
      if (typo->opacity != nullptr) {
        modifier->alpha = PropertyValueAtStart(typo->opacity, startFrame, nullptr) / 255.0f;
      }
    }
    // The legacy TextAnimatorRenderer only applies the typography properties and never the
    // animator's fill/stroke colors, so migrating them would recolor text that the legacy player
    // always drew in the document colors.
    if (animator->colorProperties != nullptr) {
      state->warn(PAGExportWarning::UnsupportedColorSource,
                  "text animator colors dropped (the legacy player does not render them)");
    }
    for (size_t selectorIndex = 0; selectorIndex < animator->selectors.size(); selectorIndex++) {
      auto* selector = animator->selectors[selectorIndex];
      if (selector->type() != pag::TextSelectorType::Range) {
        state->warn(PAGExportWarning::UnsupportedColorSource, "wiggly text selector not migrated");
        continue;
      }
      auto* legacySelector = static_cast<pag::TextRangeSelector*>(selector);
      if (legacySelector->basedOn != pag::TextSelectorBasedOn::Characters) {
        state->warn(PAGExportWarning::UnsupportedColorSource, "text selector basedOn not migrated");
      }
      auto* range = state->document->makeNode<RangeSelector>(
          baseId + std::to_string(animatorIndex) + "-selector-" + std::to_string(selectorIndex));
      range->start = PropertyValueAtStart(legacySelector->start, startFrame, nullptr);
      range->end = PropertyValueAtStart(legacySelector->end, startFrame, nullptr);
      range->offset = PropertyValueAtStart(legacySelector->offset, startFrame, nullptr);
      range->unit = ConvertSelectorUnit(legacySelector->units);
      range->shape = ConvertSelectorShape(legacySelector->shape);
      range->mode =
          ConvertSelectorMode(PropertyValueAtStart(legacySelector->mode, startFrame, nullptr));
      range->weight = PropertyValueAtStart(legacySelector->amount, startFrame, nullptr);
      range->easeIn = PropertyValueAtStart(legacySelector->easeLow, startFrame, nullptr);
      range->easeOut = PropertyValueAtStart(legacySelector->easeHigh, startFrame, nullptr);
      range->randomOrder = legacySelector->randomizeOrder;
      range->randomSeed =
          static_cast<int>(PropertyValueAtStart(legacySelector->randomSeed, startFrame, nullptr));
      modifier->selectors.push_back(range);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = range->id;
        MigrateRangeSelectorAnimation(legacySelector, frameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    }
    textBox->elements.push_back(modifier);
    if (state->currentAnimation != nullptr) {
      auto* object = state->document->makeNode<AnimationObject>();
      object->target = modifier->id;
      MigrateTextModifierAnimation(animator, frameRate, state->document, object);
      if (!object->channels.empty()) {
        state->currentAnimation->objects.push_back(object);
      }
    }
  }
}

// Legacy path text (a TextLayer with pathOption) migrates as a TextPath element after the Text
// (and any TextModifier): tgfx places the accumulated glyphs along the curve, matching the legacy
// TextPathRender. The legacy justification positions the whole run relative to the path
// (left = start, right = end, center = middle); tgfx has no justification, so the offset folds
// into firstMargin (the legacy formulas are all position + constant, so the fold is exact):
//   left:               firstMargin
//   right:              pathLength - layoutWidth + lastMargin
//   center (and full):  (pathLength - layoutWidth) / 2 + firstMargin + lastMargin
static void MigrateTextPathOptions(ConvertState* state, pag::TextLayer* legacyText,
                                   TextBox* textBox) {
  auto* options = legacyText->pathOption;
  if (options == nullptr || options->path == nullptr || options->path->maskPath == nullptr) {
    return;
  }
  auto startFrame = legacyText->startTime;
  auto* textPath =
      state->document->makeNode<TextPath>(LegacyLayerTargetId(legacyText) + "-textpath");
  auto handle = PropertyValueAtStart(options->path->maskPath, startFrame, nullptr);
  if (handle != nullptr) {
    textPath->path = ConvertPathData(state, *handle);
  }
  auto reversed = PropertyValueAtStart(options->reversedPath, startFrame, nullptr);
  auto firstMargin = PropertyValueAtStart(options->firstMargin, startFrame, nullptr);
  auto lastMargin = PropertyValueAtStart(options->lastMargin, startFrame, nullptr);
  textPath->reversed = reversed;
  textPath->perpendicular = PropertyValueAtStart(options->perpendicularToPath, startFrame, nullptr);
  auto forceAlignment = PropertyValueAtStart(options->forceAlignment, startFrame, nullptr);
  textPath->forceAlignment = forceAlignment;
  // Fold the justification into firstMargin (only the non-forceAlignment mode uses it; the
  // forceAlignment branch of the legacy MapToPathPosition ignores justification).
  if (!forceAlignment) {
    auto textDocument = legacyText->getTextDocument();
    float layoutWidth = 0.0f;
    if (textDocument != nullptr && textDocument->boxText) {
      layoutWidth = textDocument->boxTextSize.x;
    }
    auto justification = textDocument != nullptr ? textDocument->justification
                                                 : pag::ParagraphJustification::LeftJustify;
    float pathLength = 0.0f;
    if (handle != nullptr) {
      tgfx::Path path = {};
      size_t pointIndex = 0;
      const auto& points = handle->points;
      for (auto verb : handle->verbs) {
        switch (verb) {
          case pag::PathDataVerb::MoveTo:
            if (pointIndex < points.size()) {
              path.moveTo(points[pointIndex].x, points[pointIndex].y);
              pointIndex++;
            }
            break;
          case pag::PathDataVerb::LineTo:
            if (pointIndex < points.size()) {
              path.lineTo(points[pointIndex].x, points[pointIndex].y);
              pointIndex++;
            }
            break;
          case pag::PathDataVerb::CurveTo:
            if (pointIndex + 2 < points.size() + 1 && pointIndex + 2 <= points.size()) {
              path.cubicTo(points[pointIndex].x, points[pointIndex].y, points[pointIndex + 1].x,
                           points[pointIndex + 1].y, points[pointIndex + 2].x,
                           points[pointIndex + 2].y);
              pointIndex += 3;
            }
            break;
          case pag::PathDataVerb::Close:
            path.close();
            break;
        }
      }
      auto measure = tgfx::PathMeasure::MakeFrom(path);
      if (measure != nullptr) {
        pathLength = measure->getLength();
      }
    }
    switch (justification) {
      case pag::ParagraphJustification::RightJustify:
        textPath->firstMargin = pathLength - layoutWidth + lastMargin;
        break;
      case pag::ParagraphJustification::CenterJustify:
      case pag::ParagraphJustification::FullJustifyLastLineLeft:
      case pag::ParagraphJustification::FullJustifyLastLineRight:
      case pag::ParagraphJustification::FullJustifyLastLineCenter:
      case pag::ParagraphJustification::FullJustifyLastLineFull:
        textPath->firstMargin = (pathLength - layoutWidth) / 2 + firstMargin + lastMargin;
        break;
      case pag::ParagraphJustification::LeftJustify:
      default:
        textPath->firstMargin = firstMargin;
        break;
    }
  } else {
    textPath->firstMargin = firstMargin;
    textPath->lastMargin = lastMargin;
  }
  // Animated path options have no PAGX channels yet (margins are layout-only, booleans are
  // static); warn instead of silently dropping.
  if ((options->firstMargin != nullptr && options->firstMargin->animatable()) ||
      (options->lastMargin != nullptr && options->lastMargin->animatable()) ||
      (options->reversedPath != nullptr && options->reversedPath->animatable()) ||
      (options->perpendicularToPath != nullptr && options->perpendicularToPath->animatable()) ||
      (options->forceAlignment != nullptr && options->forceAlignment->animatable())) {
    state->warn(PAGExportWarning::UnsupportedColorSource,
                "animated text path options not migrated");
  }
  textBox->elements.push_back(textPath);
}

// Maps the legacy paragraph justification onto the box's inline alignment plus the last-line
// alignment. The four FullJustify variants differ only in how the last line is aligned, which is
// exactly what textAlignLast carries; point text treats all four as start alignment, so only box
// text reaches the last-line values.
TextAlignLast ConvertJustificationLast(pag::ParagraphJustification justification) {
  switch (justification) {
    case pag::ParagraphJustification::FullJustifyLastLineCenter:
      return TextAlignLast::Center;
    case pag::ParagraphJustification::FullJustifyLastLineRight:
      return TextAlignLast::End;
    case pag::ParagraphJustification::FullJustifyLastLineFull:
      return TextAlignLast::Justify;
    case pag::ParagraphJustification::FullJustifyLastLineLeft:
      return TextAlignLast::Start;
    default:
      // Every other justification aligns all lines the same way, so the PAGX last-line override
      // stays at its auto value.
      return TextAlignLast::Auto;
  }
}

TextAlign ConvertJustification(pag::ParagraphJustification justification) {
  switch (justification) {
    case pag::ParagraphJustification::CenterJustify:
      return TextAlign::Center;
    case pag::ParagraphJustification::RightJustify:
      return TextAlign::End;
    case pag::ParagraphJustification::FullJustifyLastLineLeft:
    case pag::ParagraphJustification::FullJustifyLastLineCenter:
    case pag::ParagraphJustification::FullJustifyLastLineRight:
    case pag::ParagraphJustification::FullJustifyLastLineFull:
      return TextAlign::Justify;
    case pag::ParagraphJustification::LeftJustify:
    default:
      return TextAlign::Start;
  }
}

BlendMode ConvertBlendMode(pag::BlendMode mode) {
  switch (mode) {
    case pag::BlendMode::Multiply:
      return BlendMode::Multiply;
    case pag::BlendMode::Screen:
      return BlendMode::Screen;
    case pag::BlendMode::Overlay:
      return BlendMode::Overlay;
    case pag::BlendMode::Darken:
      return BlendMode::Darken;
    case pag::BlendMode::Lighten:
      return BlendMode::Lighten;
    case pag::BlendMode::ColorDodge:
      return BlendMode::ColorDodge;
    case pag::BlendMode::ColorBurn:
      return BlendMode::ColorBurn;
    case pag::BlendMode::HardLight:
      return BlendMode::HardLight;
    case pag::BlendMode::SoftLight:
      return BlendMode::SoftLight;
    case pag::BlendMode::Difference:
      return BlendMode::Difference;
    case pag::BlendMode::Exclusion:
      return BlendMode::Exclusion;
    case pag::BlendMode::Hue:
      return BlendMode::Hue;
    case pag::BlendMode::Saturation:
      return BlendMode::Saturation;
    case pag::BlendMode::Color:
      return BlendMode::Color;
    case pag::BlendMode::Luminosity:
      return BlendMode::Luminosity;
    case pag::BlendMode::Add:
      return BlendMode::PlusLighter;
    case pag::BlendMode::Normal:
      break;
  }
  return BlendMode::Normal;
}

// Mirrors the legacy ConvertColorStop/ConvertAlphaStop expansion: a midpoint other than 0.5
// inserts an extra stop holding the halfway value at the midpoint position.
template <typename Stop, typename Value>
static void ExpandLegacyGradientStops(const std::vector<Stop>& stops, Value Stop::*field,
                                      std::vector<Value>* values, std::vector<float>* positions) {
  for (size_t i = 0; i < stops.size(); i++) {
    const auto& stop = stops[i];
    values->push_back(stop.*field);
    positions->push_back(stop.position);
    if (stop.midpoint != 0.5f && i + 1 < stops.size()) {
      const auto& next = stops[i + 1];
      values->push_back(pag::Interpolate(stop.*field, next.*field, 0.5f));
      positions->push_back(stop.position + (next.position - stop.position) * stop.midpoint);
    }
  }
}

static void AddLegacyGradientStop(PAGXDocument* document, Gradient* gradient, float position,
                                  const pag::Color& color, pag::Opacity opacity) {
  auto* colorStop = document->makeNode<ColorStop>();
  colorStop->offset = position;
  colorStop->color = ConvertColor(color);
  colorStop->color.alpha = static_cast<float>(opacity) / 255.0f;
  gradient->colorStops.push_back(colorStop);
}

// Mirrors the legacy GradientPaint stop merge: the color and alpha stop lists merge by position,
// each side interpolating the other at a merged position with the legacy 8-bit truncation, and
// past either list's end the other list's last value holds. Alpha stops placed between color
// stops therefore keep their own stops instead of being sampled only at the color positions. A
// missing alpha list counts as fully opaque.
static void AppendLegacyGradientStops(PAGXDocument* document, const pag::GradientColor& colors,
                                      Gradient* gradient) {
  std::vector<pag::Color> colorValues = {};
  std::vector<float> colorPositions = {};
  ExpandLegacyGradientStops(colors.colorStops, &pag::ColorStop::color, &colorValues,
                            &colorPositions);
  if (colorValues.empty()) {
    return;
  }
  std::vector<pag::Opacity> alphaValues = {};
  std::vector<float> alphaPositions = {};
  ExpandLegacyGradientStops(colors.alphaStops, &pag::AlphaStop::opacity, &alphaValues,
                            &alphaPositions);
  if (alphaValues.empty()) {
    alphaValues.push_back(pag::Opaque);
    alphaPositions.push_back(colorPositions.front());
  }
  size_t colorIndex = 0;
  size_t alphaIndex = 0;
  while (colorIndex < colorValues.size() && alphaIndex < alphaValues.size()) {
    auto colorPosition = colorPositions[colorIndex];
    auto alphaPosition = alphaPositions[alphaIndex];
    if (colorPosition == alphaPosition) {
      AddLegacyGradientStop(document, gradient, colorPosition, colorValues[colorIndex++],
                            alphaValues[alphaIndex++]);
    } else if (colorPosition < alphaPosition) {
      auto opacity = alphaValues[alphaIndex];
      if (alphaIndex > 0) {
        auto lastPosition = alphaPositions[alphaIndex - 1];
        auto factor = (colorPosition - lastPosition) / (alphaPosition - lastPosition);
        opacity = pag::Interpolate(alphaValues[alphaIndex - 1], alphaValues[alphaIndex], factor);
      }
      AddLegacyGradientStop(document, gradient, colorPosition, colorValues[colorIndex++], opacity);
    } else {
      auto color = colorValues[colorIndex];
      if (colorIndex > 0) {
        auto lastPosition = colorPositions[colorIndex - 1];
        auto factor = (alphaPosition - lastPosition) / (colorPosition - lastPosition);
        color = pag::Interpolate(colorValues[colorIndex - 1], colorValues[colorIndex], factor);
      }
      AddLegacyGradientStop(document, gradient, alphaPosition, color, alphaValues[alphaIndex++]);
    }
  }
  for (; colorIndex < colorValues.size(); colorIndex++) {
    AddLegacyGradientStop(document, gradient, colorPositions[colorIndex], colorValues[colorIndex],
                          alphaValues.back());
  }
  for (; alphaIndex < alphaValues.size(); alphaIndex++) {
    AddLegacyGradientStop(document, gradient, alphaPositions[alphaIndex], colorValues.back(),
                          alphaValues[alphaIndex]);
  }
}

// Shape element conversion (skeleton scope): Rectangle / Ellipse / Polystar / Path geometry
// and solid Fill / Stroke painters with static values. Trim paths, merge paths, and gradient
// painters report an issue and are skipped until their phase-3 tasks.
// Builds a PAGX gradient color source (Linear or Radial) from a legacy gradient element's
// start/end points and color stops. Alpha stops merge into the color stop list the way the
// legacy GradientPaint does, so a single color-stop list carries both. Legacy gradients use
// absolute layer-space coordinates, so fitsToGeometry stays false.
ColorSource* ConvertGradientColorSource(ConvertState* state, pag::GradientFillType fillType,
                                        const pag::Point& startPoint, const pag::Point& endPoint,
                                        const std::shared_ptr<pag::GradientColor>& colors,
                                        const std::string& id = "") {
  Gradient* gradient = nullptr;
  if (fillType == pag::GradientFillType::Linear) {
    auto* linear = state->document->makeNode<LinearGradient>(id);
    linear->startPoint = {startPoint.x, startPoint.y};
    linear->endPoint = {endPoint.x, endPoint.y};
    gradient = linear;
  } else {
    auto* radial = state->document->makeNode<RadialGradient>(id);
    radial->center = {startPoint.x, startPoint.y};
    radial->radius = sqrtf((endPoint.x - startPoint.x) * (endPoint.x - startPoint.x) +
                           (endPoint.y - startPoint.y) * (endPoint.y - startPoint.y));
    gradient = radial;
  }
  gradient->fitsToGeometry = false;
  if (colors == nullptr) {
    return gradient;
  }
  AppendLegacyGradientStops(state->document, *colors, gradient);
  return gradient;
}

// Returns a targetable id for a shape element whose properties vary over time (so its animated
// channels can attach to the node), or an empty id for a static element.
static std::string AnimatedElementId(ConvertState* state, pag::ShapeElement* element) {
  if (state->currentAnimation == nullptr) {
    return {};
  }
  std::vector<pag::TimeRange> ranges = {{0, std::numeric_limits<pag::Frame>::max()}};
  element->excludeVaryingRanges(&ranges);
  if (ranges.size() == 1 && ranges[0].start == 0 &&
      ranges[0].end == std::numeric_limits<pag::Frame>::max()) {
    return {};
  }
  return "pag-legacy-elem-" + std::to_string(state->elementIdCounter++);
}

// Migrates the animated properties of a shape element onto the node with the given id; paint
// colors and gradient geometry animate the color source node (colorId).
static void AttachShapeElementAnimation(ConvertState* state, pag::ShapeElement* element,
                                        const std::string& id, const std::string& colorId) {
  if (id.empty() || state->currentAnimation == nullptr) {
    return;
  }
  auto* object = state->document->makeNode<AnimationObject>();
  object->target = id;
  AnimationObject* colorObject = nullptr;
  if (!colorId.empty()) {
    colorObject = state->document->makeNode<AnimationObject>();
    colorObject->target = colorId;
  }
  MigrateShapeElementAnimation(element, state->currentFrameRate, state->document, object,
                               colorObject);
  if (!object->channels.empty()) {
    state->currentAnimation->objects.push_back(object);
  }
  if (colorObject != nullptr && !colorObject->channels.empty()) {
    state->currentAnimation->objects.push_back(colorObject);
  }
}

// Adds a translation to the "<baseName>.x" / "<baseName>.y" channels animating the given node, so
// a translation baked into static geometry also applies to animated values.
static void ShiftAnimatedPoint(ConvertState* state, const std::string& targetId,
                               const std::string& baseName, float dx, float dy) {
  if (targetId.empty() || state->currentAnimation == nullptr) {
    return;
  }
  for (auto* object : state->currentAnimation->objects) {
    if (object == nullptr || object->target != targetId) {
      continue;
    }
    for (auto* channel : object->channels) {
      if (channel == nullptr || channel->valueType() != ChannelValueType::Float) {
        continue;
      }
      float delta = 0.0f;
      if (channel->name == baseName + ".x") {
        delta = dx;
      } else if (channel->name == baseName + ".y") {
        delta = dy;
      } else {
        continue;
      }
      for (auto& keyframe : static_cast<TypedChannel<float>*>(channel)->keyframes) {
        keyframe.value += delta;
      }
    }
  }
}

static bool IsLegacyPaint(pag::ShapeType type) {
  return type == pag::ShapeType::Fill || type == pag::ShapeType::Stroke ||
         type == pag::ShapeType::GradientFill || type == pag::ShapeType::GradientStroke;
}

static pag::CompositeOrder LegacyPaintOrder(pag::ShapeElement* element) {
  switch (element->type()) {
    case pag::ShapeType::Fill:
      return static_cast<pag::FillElement*>(element)->composite;
    case pag::ShapeType::Stroke:
      return static_cast<pag::StrokeElement*>(element)->composite;
    case pag::ShapeType::GradientFill:
      return static_cast<pag::GradientFillElement*>(element)->composite;
    case pag::ShapeType::GradientStroke:
      return static_cast<pag::GradientStrokeElement*>(element)->composite;
    default:
      return pag::CompositeOrder::BelowPreviousInSameGroup;
  }
}

// Trim and merge consume the accumulated geometry in order, so the order in which child groups
// contribute their geometry matters to them.
static bool IsOrderSensitiveModifier(pag::ShapeType type) {
  return type == pag::ShapeType::TrimPaths || type == pag::ShapeType::MergePaths;
}

static void ConvertShapeElementList(ConvertState* state,
                                    const std::vector<pag::ShapeElement*>& elements,
                                    std::vector<Element*>* contents, pag::Frame startFrame,
                                    bool orderSensitiveAfter);

static bool HasRoundCorner(const std::vector<Element*>& elements);

// The legacy renderer accumulates every geometry of a shape group into a single path before
// painting it, so sub-paths with opposite winding cancel into holes under the non-zero rule.
// PAGX paints each geometry separately, which fills those holes; an append merge in front of the
// first painter restores the legacy union. Elements whose geometry interleaves with painters keep
// per-geometry painting because a merge there would also discard the earlier paints (MergePath
// clears the accumulated paints).
static void InsertLegacyGeometryMerge(ConvertState* state, std::vector<Element*>* elements,
                                      const std::string& id) {
  size_t firstPainter = elements->size();
  size_t geometryCount = 0;
  bool geometryAfterPainter = false;
  for (size_t i = 0; i < elements->size(); i++) {
    auto* element = (*elements)[i];
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::Fill || type == NodeType::Stroke) {
      if (firstPainter == elements->size()) {
        firstPainter = i;
      }
      continue;
    }
    if (type != NodeType::Path && type != NodeType::Rectangle && type != NodeType::Ellipse &&
        type != NodeType::Polystar) {
      continue;
    }
    geometryCount++;
    if (firstPainter != elements->size()) {
      geometryAfterPainter = true;
    }
  }
  if (geometryCount >= 2 && !geometryAfterPainter) {
    elements->insert(elements->begin() + firstPainter,
                     state->document->makeNode<MergePath>(id + "-merge"));
  }
}

// Converts one legacy shape element. orderSensitiveAfter tells a group whether a trim or merge
// later in an enclosing list consumes its geometry in order (see ConvertShapeElementList).
void ConvertShapeElement(ConvertState* state, pag::ShapeElement* element,
                         std::vector<Element*>* contents, pag::Frame startFrame,
                         bool orderSensitiveAfter) {
  if (element == nullptr) {
    return;
  }
  switch (element->type()) {
    case pag::ShapeType::Rectangle: {
      auto* legacy = static_cast<pag::RectangleElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto* rect = state->document->makeNode<Rectangle>(id);
      auto size = PropertyValueAtStart(legacy->size, startFrame, nullptr);
      rect->size = {size.x, size.y};
      auto rpos = PropertyValueAtStart(legacy->position, startFrame, nullptr);
      rect->position = {rpos.x, rpos.y};
      rect->roundness = PropertyValueAtStart(legacy->roundness, startFrame, nullptr);
      rect->reversed = legacy->reversed;
      contents->push_back(rect);
      AttachShapeElementAnimation(state, element, id, "");
      break;
    }
    case pag::ShapeType::Ellipse: {
      auto* legacy = static_cast<pag::EllipseElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto* ellipse = state->document->makeNode<Ellipse>(id);
      auto esize = PropertyValueAtStart(legacy->size, startFrame, nullptr);
      ellipse->size = {esize.x, esize.y};
      auto epos = PropertyValueAtStart(legacy->position, startFrame, nullptr);
      ellipse->position = {epos.x, epos.y};
      ellipse->reversed = legacy->reversed;
      contents->push_back(ellipse);
      AttachShapeElementAnimation(state, element, id, "");
      break;
    }
    case pag::ShapeType::PolyStar: {
      auto* legacy = static_cast<pag::PolyStarElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto* polystar = state->document->makeNode<Polystar>(id);
      polystar->type = legacy->polyType == pag::PolyStarType::Polygon ? PolystarType::Polygon
                                                                      : PolystarType::Star;
      polystar->reversed = legacy->reversed;
      polystar->pointCount =
          static_cast<int>(PropertyValueAtStart(legacy->points, startFrame, nullptr));
      auto ppos = PropertyValueAtStart(legacy->position, startFrame, nullptr);
      polystar->position = {ppos.x, ppos.y};
      polystar->rotation = PropertyValueAtStart(legacy->rotation, startFrame, nullptr);
      polystar->innerRadius = PropertyValueAtStart(legacy->innerRadius, startFrame, nullptr);
      polystar->outerRadius = PropertyValueAtStart(legacy->outerRadius, startFrame, nullptr);
      // Legacy roundness is a Percent already in the 0-1 range, matching PAGX.
      polystar->innerRoundness = PropertyValueAtStart(legacy->innerRoundness, startFrame, nullptr);
      polystar->outerRoundness = PropertyValueAtStart(legacy->outerRoundness, startFrame, nullptr);
      contents->push_back(polystar);
      AttachShapeElementAnimation(state, element, id, "");
      break;
    }
    case pag::ShapeType::ShapePath: {
      auto* legacy = static_cast<pag::ShapePathElement*>(element);
      bool pathAnimated = false;
      auto handle = PropertyValueAtStart(legacy->shapePath, startFrame, &pathAnimated);
      if (handle != nullptr) {
        // An animated outline rides the Path node's "data" channel (spec 6.1); the node needs a
        // targetable id for the channel object, while static outlines keep the id-less inline
        // serialization.
        auto shapeId = pathAnimated
                           ? "pag-legacy-shape-" + std::to_string(state->shapePathIdCounter++)
                           : std::string();
        auto* path = state->document->makeNode<Path>(shapeId);
        path->data = ConvertPathData(state, *handle);
        contents->push_back(path);
        if (pathAnimated && state->currentAnimation != nullptr) {
          auto* object = state->document->makeNode<AnimationObject>();
          object->target = shapeId;
          MigratePathDataChannel(legacy->shapePath, "data", shapeId, state->document, object);
          if (!object->channels.empty()) {
            state->currentAnimation->objects.push_back(object);
          }
        }
      }
      break;
    }
    case pag::ShapeType::Fill: {
      auto* legacy = static_cast<pag::FillElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto colorId = id.empty() ? std::string() : id + "-color";
      auto* fill = state->document->makeNode<Fill>(id);
      auto* solid = state->document->makeNode<SolidColor>(colorId);
      auto color = PropertyValueAtStart(legacy->color, startFrame, nullptr);
      solid->color = ConvertColor(color);
      auto opacity = PropertyValueAtStart(legacy->opacity, startFrame, nullptr);
      fill->alpha = opacity / 255.0f;
      fill->color = solid;
      fill->fillRule =
          legacy->fillRule == pag::FillRule::NonZeroWinding ? FillRule::Winding : FillRule::EvenOdd;
      contents->push_back(fill);
      AttachShapeElementAnimation(state, element, id, colorId);
      break;
    }
    case pag::ShapeType::Stroke: {
      auto* legacy = static_cast<pag::StrokeElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto colorId = id.empty() ? std::string() : id + "-color";
      auto* stroke = state->document->makeNode<Stroke>(id);
      auto* solid = state->document->makeNode<SolidColor>(colorId);
      solid->color = ConvertColor(PropertyValueAtStart(legacy->color, startFrame, nullptr));
      stroke->color = solid;
      stroke->alpha = PropertyValueAtStart(legacy->opacity, startFrame, nullptr) / 255.0f;
      stroke->width = PropertyValueAtStart(legacy->strokeWidth, startFrame, nullptr);
      // Dash pattern, cap, join and miter limit complete the stroke style; the enums share
      // their order across the legacy and PAGX definitions.
      for (auto* dash : legacy->dashes) {
        stroke->dashes.push_back(PropertyValueAtStart(dash, startFrame, nullptr));
      }
      stroke->dashOffset = PropertyValueAtStart(legacy->dashOffset, startFrame, nullptr);
      stroke->cap = static_cast<LineCap>(static_cast<int>(legacy->lineCap));
      stroke->join = static_cast<LineJoin>(static_cast<int>(legacy->lineJoin));
      if (legacy->miterLimit != nullptr) {
        stroke->miterLimit = PropertyValueAtStart(legacy->miterLimit, startFrame, nullptr);
      }
      contents->push_back(stroke);
      AttachShapeElementAnimation(state, element, id, colorId);
      break;
    }
    case pag::ShapeType::ShapeGroup: {
      auto* legacy = static_cast<pag::ShapeGroupElement*>(element);
      auto* group = state->document->makeNode<Group>("pag-legacy-group-" +
                                                     std::to_string(state->groupIdCounter++));
      // The group's own ShapeTransform places/scales its contents; dropping it would render
      // the children at identity. The PAGX Group position is layout-driven (the content bounds
      // land at the position), which does not reproduce the legacy content-space translation,
      // so a static translation-only transform bakes directly into the child geometry; other
      // transforms map onto the group's decomposed fields with the position passed through.
      bool bakeTranslate = false;
      float bakeX = 0.0f;
      float bakeY = 0.0f;
      if (legacy->transform != nullptr) {
        auto* t = legacy->transform;
        auto anchor = PropertyValueAtStart(t->anchorPoint, startFrame, nullptr);
        auto position = PropertyValueAtStart(t->position, startFrame, nullptr);
        auto scale = PropertyValueAtStart(t->scale, startFrame, nullptr);
        group->rotation = PropertyValueAtStart(t->rotation, startFrame, nullptr);
        group->skew = PropertyValueAtStart(t->skew, startFrame, nullptr);
        group->skewAxis = PropertyValueAtStart(t->skewAxis, startFrame, nullptr);
        auto opacity = PropertyValueAtStart(t->opacity, startFrame, nullptr);
        group->alpha = opacity / 255.0f;
        auto identityScale = scale.x == 1.0f && scale.y == 1.0f;
        auto identityRest =
            group->rotation == 0.0f && group->skew == 0.0f && anchor.x == 0.0f && anchor.y == 0.0f;
        auto transformAnimated = (t->position != nullptr && t->position->animatable()) ||
                                 (t->scale != nullptr && t->scale->animatable()) ||
                                 (t->rotation != nullptr && t->rotation->animatable()) ||
                                 (t->anchorPoint != nullptr && t->anchorPoint->animatable());
        if (identityScale && identityRest && !transformAnimated) {
          bakeTranslate = true;
          bakeX = position.x;
          bakeY = position.y;
        } else {
          group->anchor = {anchor.x, anchor.y};
          group->position = {position.x, position.y};
          group->scale = {scale.x, scale.y};
          if (state->currentAnimation != nullptr) {
            auto* object = state->document->makeNode<AnimationObject>();
            object->target = group->id;
            MigrateGroupTransformAnimation(t, state->currentFrameRate, state->document, object);
            if (!object->channels.empty()) {
              state->currentAnimation->objects.push_back(object);
            }
          }
        }
      }
      ConvertShapeElementList(state, legacy->elements, &group->elements, startFrame,
                              orderSensitiveAfter);
      InsertLegacyGeometryMerge(state, &group->elements, group->id);
      if (bakeTranslate && (bakeX != 0.0f || bakeY != 0.0f)) {
        for (auto* element : group->elements) {
          if (element == nullptr) {
            continue;
          }
          // Animated positions override the static field, so the bake shifts their channels too.
          ShiftAnimatedPoint(state, element->id, "position", bakeX, bakeY);
          switch (element->nodeType()) {
            case NodeType::Rectangle:
              static_cast<Rectangle*>(element)->position.x += bakeX;
              static_cast<Rectangle*>(element)->position.y += bakeY;
              break;
            case NodeType::Ellipse:
              static_cast<Ellipse*>(element)->position.x += bakeX;
              static_cast<Ellipse*>(element)->position.y += bakeY;
              break;
            case NodeType::Polystar:
              static_cast<Polystar*>(element)->position.x += bakeX;
              static_cast<Polystar*>(element)->position.y += bakeY;
              break;
            case NodeType::Path:
              static_cast<Path*>(element)->position.x += bakeX;
              static_cast<Path*>(element)->position.y += bakeY;
              break;
            case NodeType::Group:
              static_cast<Group*>(element)->position.x += bakeX;
              static_cast<Group*>(element)->position.y += bakeY;
              break;
            case NodeType::Fill:
            case NodeType::Stroke: {
              // A fitsToGeometry=false gradient lives in the same space as the geometry, so
              // the baked translation must shift its anchor points too, or the gradient
              // stays behind while the geometry moves and degenerates to a flat color.
              auto* colorSource = element->nodeType() == NodeType::Fill
                                      ? static_cast<Fill*>(element)->color
                                      : static_cast<Stroke*>(element)->color;
              if (colorSource == nullptr || colorSource->nodeType() == NodeType::SolidColor ||
                  colorSource->nodeType() == NodeType::ImagePattern) {
                break;
              }
              ShiftAnimatedPoint(state, colorSource->id, "startPoint", bakeX, bakeY);
              ShiftAnimatedPoint(state, colorSource->id, "endPoint", bakeX, bakeY);
              ShiftAnimatedPoint(state, colorSource->id, "center", bakeX, bakeY);
              if (colorSource->nodeType() == NodeType::LinearGradient) {
                auto* linear = static_cast<LinearGradient*>(colorSource);
                linear->startPoint.x += bakeX;
                linear->startPoint.y += bakeY;
                linear->endPoint.x += bakeX;
                linear->endPoint.y += bakeY;
              } else if (colorSource->nodeType() == NodeType::RadialGradient) {
                auto* radial = static_cast<RadialGradient*>(colorSource);
                radial->center.x += bakeX;
                radial->center.y += bakeY;
              }
              break;
            }
            default:
              break;
          }
        }
      }
      contents->push_back(group);
      break;
    }
    case pag::ShapeType::GradientFill: {
      auto* legacy = static_cast<pag::GradientFillElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto colorId = id.empty() ? std::string() : id + "-color";
      auto* fill = state->document->makeNode<Fill>(id);
      fill->color = ConvertGradientColorSource(
          state, legacy->fillType, PropertyValueAtStart(legacy->startPoint, startFrame, nullptr),
          PropertyValueAtStart(legacy->endPoint, startFrame, nullptr),
          PropertyValueAtStart(legacy->colors, startFrame, nullptr), colorId);
      fill->alpha = PropertyValueAtStart(legacy->opacity, startFrame, nullptr) / 255.0f;
      fill->fillRule =
          legacy->fillRule == pag::FillRule::NonZeroWinding ? FillRule::Winding : FillRule::EvenOdd;
      contents->push_back(fill);
      AttachShapeElementAnimation(state, element, id, colorId);
      break;
    }
    case pag::ShapeType::GradientStroke: {
      auto* legacy = static_cast<pag::GradientStrokeElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto colorId = id.empty() ? std::string() : id + "-color";
      auto* stroke = state->document->makeNode<Stroke>(id);
      stroke->color = ConvertGradientColorSource(
          state, legacy->fillType, PropertyValueAtStart(legacy->startPoint, startFrame, nullptr),
          PropertyValueAtStart(legacy->endPoint, startFrame, nullptr),
          PropertyValueAtStart(legacy->colors, startFrame, nullptr), colorId);
      stroke->alpha = PropertyValueAtStart(legacy->opacity, startFrame, nullptr) / 255.0f;
      stroke->width = PropertyValueAtStart(legacy->strokeWidth, startFrame, nullptr);
      stroke->cap = static_cast<LineCap>(legacy->lineCap);
      stroke->join = static_cast<LineJoin>(legacy->lineJoin);
      stroke->miterLimit = PropertyValueAtStart(legacy->miterLimit, startFrame, nullptr);
      if (legacy->dashOffset != nullptr) {
        stroke->dashOffset = PropertyValueAtStart(legacy->dashOffset, startFrame, nullptr);
      }
      for (auto* dash : legacy->dashes) {
        stroke->dashes.push_back(PropertyValueAtStart(dash, startFrame, nullptr));
      }
      contents->push_back(stroke);
      AttachShapeElementAnimation(state, element, id, colorId);
      break;
    }
    case pag::ShapeType::MergePaths: {
      auto* legacy = static_cast<pag::MergePathsElement*>(element);
      auto* merge = state->document->makeNode<MergePath>();
      // The enum orders differ (legacy Merge/Add/Subtract/Intersect/ExcludeIntersections), so the
      // modes map by meaning, matching the path ops of the legacy ApplyMergePaths.
      switch (legacy->mode) {
        case pag::MergePathsMode::Merge:
          merge->mode = MergePathMode::Append;
          break;
        case pag::MergePathsMode::Add:
          merge->mode = MergePathMode::Union;
          break;
        case pag::MergePathsMode::Subtract:
          merge->mode = MergePathMode::Difference;
          break;
        case pag::MergePathsMode::Intersect:
          merge->mode = MergePathMode::Intersect;
          break;
        case pag::MergePathsMode::ExcludeIntersections:
          merge->mode = MergePathMode::Xor;
          break;
      }
      contents->push_back(merge);
      break;
    }
    case pag::ShapeType::TrimPaths: {
      auto* legacy = static_cast<pag::TrimPathsElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto* trim = state->document->makeNode<TrimPath>(id);
      // Legacy start/end are Percent values already in the 0-1 range, matching PAGX.
      trim->start = PropertyValueAtStart(legacy->start, startFrame, nullptr);
      trim->end = PropertyValueAtStart(legacy->end, startFrame, nullptr);
      trim->offset = PropertyValueAtStart(legacy->offset, startFrame, nullptr);
      trim->type = legacy->trimType == pag::TrimPathsType::Individually ? TrimType::Separate
                                                                        : TrimType::Continuous;
      contents->push_back(trim);
      AttachShapeElementAnimation(state, element, id, "");
      break;
    }
    case pag::ShapeType::Repeater: {
      auto* legacy = static_cast<pag::RepeaterElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto* repeater = state->document->makeNode<Repeater>(id);
      repeater->copies = PropertyValueAtStart(legacy->copies, startFrame, nullptr);
      repeater->offset = PropertyValueAtStart(legacy->offset, startFrame, nullptr);
      repeater->order = legacy->composite == pag::RepeaterOrder::Above
                            ? RepeaterOrder::AboveOriginal
                            : RepeaterOrder::BelowOriginal;
      if (legacy->transform != nullptr) {
        auto anchorPoint =
            PropertyValueAtStart(legacy->transform->anchorPoint, startFrame, nullptr);
        repeater->anchor = {anchorPoint.x, anchorPoint.y};
        auto position = PropertyValueAtStart(legacy->transform->position, startFrame, nullptr);
        repeater->position = {position.x, position.y};
        auto scale = PropertyValueAtStart(legacy->transform->scale, startFrame, nullptr);
        repeater->scale = {scale.x, scale.y};
        repeater->rotation = PropertyValueAtStart(legacy->transform->rotation, startFrame, nullptr);
        repeater->startAlpha =
            PropertyValueAtStart(legacy->transform->startOpacity, startFrame, nullptr) / 255.0f;
        repeater->endAlpha =
            PropertyValueAtStart(legacy->transform->endOpacity, startFrame, nullptr) / 255.0f;
      }
      contents->push_back(repeater);
      AttachShapeElementAnimation(state, element, id, "");
      break;
    }
    case pag::ShapeType::RoundCorners: {
      auto* legacy = static_cast<pag::RoundCornersElement*>(element);
      auto id = AnimatedElementId(state, element);
      auto* round = state->document->makeNode<RoundCorner>(id);
      round->radius = PropertyValueAtStart(legacy->radius, startFrame, nullptr);
      contents->push_back(round);
      AttachShapeElementAnimation(state, element, id, "");
      break;
    }
    default:
      state->warn(PAGExportWarning::UnsupportedColorSource, "unsupported shape element");
      break;
  }
}

// Converts a legacy shape content list and restores the legacy paint stacking. The legacy renderer
// stacks the render items of a list (paints and child groups) by insertion: a child group and a
// BelowPreviousInSameGroup paint go to the BOTTOM, an AbovePreviousInSameGroup paint to the top.
// PAGX paints in document order (later on top) with otherwise identical accumulation semantics,
// so the converted elements are permuted into the legacy bottom-to-top order where that is exact:
// a contiguous run of paints after all geometry and modifiers (every paint sees the same
// geometry), or a list whose only render items are child groups (no painter consumes their
// geometry here, and no trim or merge consumes it in order further up). Other mixes would need a
// paint to sit below a group while still painting its geometry, which document order cannot
// express; they keep document order and are reported.
// True when the element list contains a RoundCorner, looking through nested shape groups.
static bool HasRoundCorner(const std::vector<Element*>& elements) {
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::RoundCorner) {
      return true;
    }
    if (element->nodeType() == NodeType::Group &&
        HasRoundCorner(static_cast<Group*>(element)->elements)) {
      return true;
    }
  }
  return false;
}

static void ConvertShapeElementList(ConvertState* state,
                                    const std::vector<pag::ShapeElement*>& elements,
                                    std::vector<Element*>* contents, pag::Frame startFrame,
                                    bool orderSensitiveAfter) {
  std::vector<bool> sensitiveAfter(elements.size(), false);
  bool laterSensitive = false;
  for (size_t i = elements.size(); i > 0; i--) {
    sensitiveAfter[i - 1] = orderSensitiveAfter || laterSensitive;
    if (elements[i - 1] != nullptr && IsOrderSensitiveModifier(elements[i - 1]->type())) {
      laterSensitive = true;
    }
  }
  std::vector<std::pair<size_t, size_t>> ranges = {};
  for (size_t i = 0; i < elements.size(); i++) {
    auto begin = contents->size();
    ConvertShapeElement(state, elements[i], contents, startFrame, sensitiveAfter[i]);
    ranges.emplace_back(begin, contents->size());
  }

  std::vector<size_t> renderItems = {};
  std::vector<size_t> stack = {};
  bool hasGroup = false;
  bool hasPaint = false;
  bool hasModifier = false;
  size_t firstPaint = elements.size();
  size_t lastPaint = 0;
  for (size_t i = 0; i < elements.size(); i++) {
    if (elements[i] == nullptr) {
      continue;
    }
    auto type = elements[i]->type();
    if (type == pag::ShapeType::MergePaths) {
      // A merge replaces everything accumulated so far with the merged path: earlier groups and
      // paints stop being render items in both renderers, so stacking restarts after it.
      renderItems.clear();
      stack.clear();
      hasGroup = false;
      hasPaint = false;
      firstPaint = elements.size();
      lastPaint = 0;
      hasModifier = true;
    } else if (type == pag::ShapeType::ShapeGroup) {
      hasGroup = true;
      renderItems.push_back(i);
      stack.insert(stack.begin(), i);
    } else if (IsLegacyPaint(type)) {
      hasPaint = true;
      firstPaint = std::min(firstPaint, i);
      lastPaint = i;
      renderItems.push_back(i);
      if (LegacyPaintOrder(elements[i]) == pag::CompositeOrder::AbovePreviousInSameGroup) {
        stack.push_back(i);
      } else {
        stack.insert(stack.begin(), i);
      }
    } else if (type != pag::ShapeType::Rectangle && type != pag::ShapeType::Ellipse &&
               type != pag::ShapeType::PolyStar && type != pag::ShapeType::ShapePath) {
      hasModifier = true;
    }
  }
  if (stack == renderItems) {
    return;
  }
  bool paintRunContiguous = hasPaint;
  for (size_t i = firstPaint; hasPaint && i <= lastPaint; i++) {
    if (elements[i] == nullptr || !IsLegacyPaint(elements[i]->type())) {
      paintRunContiguous = false;
    }
  }
  bool groupsOnly = !hasPaint && !hasModifier && !orderSensitiveAfter;
  if ((hasGroup || !paintRunContiguous) && !groupsOnly) {
    state->warn(PAGExportWarning::AnimatedContentSkipped,
                "legacy shape paint stacking order approximated");
    return;
  }
  // Both exact cases permute the render items between their own slots: collect the converted
  // elements in the legacy bottom-to-top order, then write them back over the render-item slots
  // in document order (geometry and modifiers between groups stay where they are).
  std::vector<Element*> stacked = {};
  for (auto index : stack) {
    for (auto k = ranges[index].first; k < ranges[index].second; k++) {
      stacked.push_back((*contents)[k]);
    }
  }
  size_t next = 0;
  for (auto index : renderItems) {
    for (auto k = ranges[index].first; k < ranges[index].second; k++) {
      (*contents)[k] = stacked[next++];
    }
  }
}

// Collects the animated channels of one legacy layer into a new AnimationObject under the
// given animation. Returns the object, or nullptr when the layer has no animation at all.
// Legacy matrix of one transform at a frame, matching the legacy RenderTransform order:
// translate(-anchor) * scale * rotate * translate(position).
static void BuildLegacyTransformMatrix(pag::Transform2D* transform, pag::Frame frame,
                                       tgfx::Matrix* out) {
  out->setIdentity();
  if (transform == nullptr) {
    return;
  }
  auto anchor = transform->anchorPoint->getValueAt(frame);
  auto scale = transform->scale->getValueAt(frame);
  pag::Point position = {};
  if (transform->position != nullptr) {
    position = transform->position->getValueAt(frame);
  } else {
    position.x = transform->xPosition->getValueAt(frame);
    position.y = transform->yPosition->getValueAt(frame);
  }
  out->postTranslate(-anchor.x, -anchor.y);
  out->postScale(scale.x, scale.y);
  out->postRotate(transform->rotation->getValueAt(frame));
  out->postTranslate(position.x, position.y);
}

static bool TransformIsAnimated(pag::Transform2D* transform) {
  if (transform == nullptr) {
    return false;
  }
  auto animated = [](auto* property) { return property != nullptr && property->animatable(); };
  return animated(transform->anchorPoint) || animated(transform->position) ||
         animated(transform->xPosition) || animated(transform->yPosition) ||
         animated(transform->scale) || animated(transform->rotation);
}

// The full world matrix of a parented layer at a frame, in the LEGACY composition order:
// TransformCache::createCache renders the child matrix first, then post-concats each parent
// walking outward (direct parent first), i.e. child * direct * grandparent * ... * outermost.
static tgfx::Matrix ParentedWorldMatrixAt(pag::Layer* legacyLayer, pag::Frame frame) {
  auto world = tgfx::Matrix::I();
  BuildLegacyTransformMatrix(legacyLayer->transform, frame, &world);
  for (auto* parent = legacyLayer->parent; parent != nullptr; parent = parent->parent) {
    tgfx::Matrix matrix = tgfx::Matrix::I();
    BuildLegacyTransformMatrix(parent->transform, frame, &matrix);
    world.postConcat(matrix);
  }
  return world;
}

static Matrix3D ToMatrix3D(const tgfx::Matrix& matrix) {
  auto result = Matrix3D();
  result.setRowColumn(0, 0, matrix.getScaleX());
  result.setRowColumn(1, 0, matrix.getSkewY());
  result.setRowColumn(0, 1, matrix.getSkewX());
  result.setRowColumn(1, 1, matrix.getScaleY());
  result.setRowColumn(0, 3, matrix.getTranslateX());
  result.setRowColumn(1, 3, matrix.getTranslateY());
  return result;
}

// Parented layers fold the whole parent-chain transform into the layer matrix (flattening
// option A): the matrix wins over the decomposed fields (priority matrix3D > matrix >
// decomposed, spec 6.2) and the layer keeps its own timeline slot, so the rendering order
// stays exactly the legacy array order.
static void ApplyParentedStaticMatrix(pag::Layer* legacyLayer, Layer* child) {
  if (legacyLayer->parent == nullptr || child == nullptr) {
    return;
  }
  auto world = ParentedWorldMatrixAt(legacyLayer, legacyLayer->startTime);
  // The matrix carries the FULL world transform (linear + translation). The renderer
  // composes renderPosition() (resolved from x/y) ON TOP of the effective matrix, so the
  // authored x/y must be zeroed or the layer translation applies twice.
  child->x = 0.0f;
  child->y = 0.0f;
  if (!world.isIdentity()) {
    child->matrix = {world.getScaleX(), world.getSkewY(),      world.getSkewX(),
                     world.getScaleY(), world.getTranslateX(), world.getTranslateY()};
  }
}

// Bakes the parented layer world matrix per frame into a matrix3D Hold channel: the legacy
// renderer evaluates every property per frame, so per-frame holds are exactly equivalent and
// survive any parent/child animation combination. Only the geometric channels are baked;
// alpha and visible stay decomposed on the same object.
static void BakeParentedMatrixAnimation(ConvertState* state, pag::Layer* legacyLayer,
                                        float frameRate, AnimationObject* object) {
  (void)frameRate;
  bool animated = TransformIsAnimated(legacyLayer->transform);
  for (auto* parent = legacyLayer->parent; parent != nullptr && !animated;
       parent = parent->parent) {
    animated = TransformIsAnimated(parent->transform);
  }
  if (!animated) {
    return;
  }
  auto start = legacyLayer->startTime;
  auto end = start + legacyLayer->duration;
  auto* channel = state->document->makeNode<TypedChannel<Matrix3D>>();
  channel->name = "matrix3D";
  for (auto frame = start; frame <= end; frame++) {
    auto world = ParentedWorldMatrixAt(legacyLayer, frame);
    Keyframe<Matrix3D> matrixKey = {};
    matrixKey.time = frame;
    matrixKey.value = ToMatrix3D(world);
    matrixKey.interpolation = KeyframeInterpolationType::Hold;
    channel->keyframes.push_back(matrixKey);
  }
  if (!channel->keyframes.empty()) {
    object->channels.push_back(channel);
  }
}

AnimationObject* MigrateLayerAnimation(ConvertState* state, pag::Layer* legacyLayer,
                                       Animation* animation, float frameRate) {
  auto* object = state->document->makeNode<AnimationObject>();
  object->target = LegacyLayerTargetId(legacyLayer);
  if (legacyLayer->parent != nullptr) {
    // Parented layers bake the whole transform chain into matrix3D (the decomposed channels
    // would animate in the wrong space after flattening); opacity is not geometric, so it stays
    // its own alpha channel, and visibility stays decomposed as well.
    BakeParentedMatrixAnimation(state, legacyLayer, frameRate, object);
    MigrateLayerOpacityAnimation(legacyLayer->transform, frameRate, state->document, object);
  } else {
    MigrateTransform2DAnimation(legacyLayer->transform, frameRate, state->document, object);
  }
  MigrateLayerVisibility(legacyLayer, state->document, object);
  if (object->channels.empty()) {
    return nullptr;
  }
  animation->objects.push_back(object);
  return object;
}

// Creates the per-composition animation holding every layer's migrated channels; the
// composition scope auto-plays it (spec 5.4) and time-locked parents position it (6.3).
Animation* EnsureCompositionAnimation(ConvertState* state, pag::VectorComposition* legacy) {
  auto it = state->compositionAnimations.find(legacy);
  if (it != state->compositionAnimations.end()) {
    return it->second;
  }
  auto* animation = state->document->makeNode<Animation>();
  animation->id = LegacyCompositionAnimationId(legacy);
  animation->frameRate = legacy->frameRate;
  animation->duration = legacy->duration;
  animation->loop = LoopMode::Once;
  state->compositionAnimations[legacy] = animation;
  return animation;
}

// The legacy renderer clips a layer's content with its mask paths BEFORE the effects, motion
// blur and layer styles run (LayerRenderer saves the filter layer first, then the mask clip, and
// draws the content inside both). tgfx applies layer filters in the offscreen pass and the mask
// only when the offscreen result is drawn, i.e. after the filters; layer styles are painted with
// the content, i.e. also after the mask is deferred. A layer that carries both a mask path and a
// filter or style is therefore wrapped in an inner layer that owns the content and the mask, so
// the filter/style samples the already-masked raster and the mask edge gets the same blur or
// shadow clipping.
static void WrapMaskedFilterLayers(PAGXDocument* document, Layer* layer) {
  for (auto* child : layer->children) {
    WrapMaskedFilterLayers(document, child);
  }
  if (layer->maskPaths.empty() ||
      (layer->filters.empty() && !layer->motionBlur && layer->styles.empty())) {
    return;
  }
  // Precompose mounts keep their layer-level timelines; wrapping them would move the time lock
  // away from the composition reference.
  if (layer->composition != nullptr) {
    return;
  }
  auto* inner = document->makeNode<Layer>(layer->id + "-masked");
  inner->width = layer->width;
  inner->height = layer->height;
  inner->contents = std::move(layer->contents);
  inner->children = std::move(layer->children);
  inner->maskPaths = std::move(layer->maskPaths);
  inner->mask = layer->mask;
  inner->maskType = layer->maskType;
  layer->contents.clear();
  layer->children.clear();
  layer->maskPaths.clear();
  layer->mask = nullptr;
  layer->children.push_back(inner);
}

// Forward declaration for the precompose conversion.
Layer* ConvertLayer(ConvertState* state, pag::Layer* legacyLayer, float parentFrameRate);
Composition* ConvertComposition(ConvertState* state, pag::VectorComposition* legacy,
                                float parentFrameRate);
Composition* ConvertSequenceComposition(ConvertState* state, pag::Composition* legacy);
Image* MakeSequenceImage(ConvertState* state, const std::shared_ptr<Data>& data, float frameRate,
                         uint32_t frameCount, uint32_t width, uint32_t height, uint8_t mediaType);

// Wraps an encoded sequence container into an Image node carrying the scheduling metadata.
Image* MakeSequenceImage(ConvertState* state, const std::shared_ptr<Data>& data, float frameRate,
                         uint32_t frameCount, uint32_t width, uint32_t height, uint8_t mediaType) {
  auto* image = state->document->makeNode<Image>();
  image->isSequence = true;
  image->sequenceMediaType = mediaType;
  image->data = data;
  image->sequenceFrameRate = frameRate;
  image->sequenceFrameCount = frameCount;
  image->logicalWidth = width;
  image->logicalHeight = height;
  return image;
}

// Converts a legacy video/bitmap sequence composition (spec 3.3): every sequence becomes one
// ImageTable sequence entry with its frames stored as-is; the last sequence - the one the
// legacy runtime renders (Sequence::Get picks the back for best quality) - drives a
// full-frame image pattern layer. Runtime frame scheduling lands with the sequence player;
// until then the entry carries the data and the pattern presents the structure.
Composition* ConvertSequenceComposition(ConvertState* state, pag::Composition* legacy) {
  if (legacy == nullptr) {
    return nullptr;
  }
  auto it = state->compositionNodes.find(legacy);
  if (it != state->compositionNodes.end()) {
    return it->second;
  }
  auto* composition =
      state->document->makeNode<Composition>("pag-legacy-comp-" + std::to_string(legacy->uniqueID));
  composition->width = legacy->width;
  composition->height = legacy->height;
  state->compositionNodes[legacy] = composition;
  // Audio (spec 3.4): same carry as vector compositions.
  if (legacy->audioBytes != nullptr) {
    composition->audioData =
        Data::MakeWithCopy(legacy->audioBytes->data(), legacy->audioBytes->length());
    composition->audioStartTime =
        legacy->frameRate > 0 ? static_cast<float>(legacy->audioStartTime) / legacy->frameRate
                              : 0.0f;
  }
  Image* primaryImage = nullptr;
  if (legacy->type() == pag::CompositionType::Video) {
    auto* video = static_cast<pag::VideoComposition*>(legacy);
    for (auto* sequence : video->sequences) {
      if (sequence == nullptr) {
        continue;
      }
      VideoSequenceContainer container = {};
      container.frameRate = sequence->frameRate;
      container.width = static_cast<uint32_t>(sequence->width);
      container.height = static_cast<uint32_t>(sequence->height);
      container.alphaStartX = sequence->alphaStartX;
      container.alphaStartY = sequence->alphaStartY;
      for (auto* header : sequence->headers) {
        if (header != nullptr) {
          container.headers.push_back(Data::MakeWithCopy(header->data(), header->length()));
        }
      }
      for (auto* frame : sequence->frames) {
        VideoSequenceFrame containerFrame = {};
        containerFrame.isKeyframe = frame->isKeyframe;
        containerFrame.frameIndex = static_cast<uint32_t>(frame->frame);
        if (frame->fileBytes != nullptr) {
          containerFrame.data =
              Data::MakeWithCopy(frame->fileBytes->data(), frame->fileBytes->length());
        }
        container.frames.push_back(containerFrame);
      }
      for (auto& range : sequence->staticTimeRanges) {
        if (range.start >= 0 && range.end >= range.start) {
          container.staticRanges.push_back(
              {static_cast<uint32_t>(range.start), static_cast<uint32_t>(range.end)});
        }
      }
      auto* image = MakeSequenceImage(
          state, SequenceCodec::EncodeVideoSequence(container), container.frameRate,
          static_cast<uint32_t>(container.frames.size()), container.width, container.height, 2);
      if (sequence == video->sequences.back()) {
        primaryImage = image;
      }
    }
  } else if (legacy->type() == pag::CompositionType::Bitmap) {
    auto* bitmap = static_cast<pag::BitmapComposition*>(legacy);
    for (auto* sequence : bitmap->sequences) {
      if (sequence == nullptr) {
        continue;
      }
      BitmapSequenceContainer container = {};
      container.frameRate = sequence->frameRate;
      container.width = static_cast<uint32_t>(sequence->width);
      container.height = static_cast<uint32_t>(sequence->height);
      for (auto* frame : sequence->frames) {
        BitmapSequenceFrame containerFrame = {};
        containerFrame.isKeyframe = frame->isKeyframe;
        for (auto* rect : frame->bitmaps) {
          BitmapSequenceBlock block = {};
          block.x = rect->x;
          block.y = rect->y;
          if (rect->fileBytes != nullptr) {
            block.data = Data::MakeWithCopy(rect->fileBytes->data(), rect->fileBytes->length());
          }
          containerFrame.bitmaps.push_back(block);
        }
        container.frames.push_back(containerFrame);
      }
      auto* image = MakeSequenceImage(
          state, SequenceCodec::EncodeBitmapSequence(container), container.frameRate,
          static_cast<uint32_t>(container.frames.size()), container.width, container.height, 3);
      if (sequence == bitmap->sequences.back()) {
        primaryImage = image;
      }
    }
  }
  if (primaryImage != nullptr) {
    auto* layer = state->document->makeNode<Layer>();
    layer->width = composition->width;
    layer->height = composition->height;
    auto* rect = state->document->makeNode<Rectangle>();
    rect->size.width = composition->width;
    rect->size.height = composition->height;
    // Center the rectangle on the composition so it covers [0, width] x [0, height]; the
    // default position (0, 0) would leave the geometry centered on the origin and only the
    // bottom-right quadrant of the composition would be covered.
    rect->position.x = composition->width / 2.0f;
    rect->position.y = composition->height / 2.0f;
    layer->contents.push_back(rect);
    auto* fill = state->document->makeNode<Fill>();
    auto* pattern = state->document->makeNode<ImagePattern>();
    pattern->image = primaryImage;
    pattern->scaleMode = ScaleMode::Stretch;
    // The legacy renderer draws sequence frames with a plain image draw, which samples the edge
    // texels with clamping. Clamp also keeps decoded YUV video frames drawable: tgfx's tiled
    // (non-clamp) texture sampling does not support YUV textures and would draw nothing.
    pattern->tileModeX = TileMode::Clamp;
    pattern->tileModeY = TileMode::Clamp;
    fill->color = pattern;
    layer->contents.push_back(fill);
    composition->layers.push_back(layer);
  }
  return composition;
}

// Converts a legacy composition into a Composition node, recursively converting its layers.
Composition* ConvertComposition(ConvertState* state, pag::VectorComposition* legacy,
                                float parentFrameRate) {
  if (legacy == nullptr) {
    return nullptr;
  }
  auto it = state->compositionNodes.find(legacy);
  if (it != state->compositionNodes.end()) {
    return it->second;
  }
  auto* composition =
      state->document->makeNode<Composition>("pag-legacy-comp-" + std::to_string(legacy->uniqueID));
  composition->width = legacy->width;
  composition->height = legacy->height;
  state->compositionNodes[legacy] = composition;
  // The composition being filled is the editable-attachment scope for its layers (spec 7.2).
  auto* previousComposition = state->currentComposition;
  state->currentComposition = composition;
  // Audio (spec 3.4): the AAC stream is carried as-is; the start time converts from legacy
  // frames to seconds on the composition's frame rate.
  if (legacy->audioBytes != nullptr) {
    composition->audioData =
        Data::MakeWithCopy(legacy->audioBytes->data(), legacy->audioBytes->length());
    composition->audioStartTime =
        legacy->frameRate > 0 ? static_cast<float>(legacy->audioStartTime) / legacy->frameRate
                              : 0.0f;
  }
  // Legacy files follow the AE stacking convention (the first layer in the list is the
  // topmost), while PAGX paints layers in document order (the first layer is the bottom,
  // matching CSS). Push the converted layers in reverse so the visual stacking is preserved.
  // topmost), while PAGX paints layers in document order (the first layer is the bottom,
  // matching CSS). Push the converted layers in reverse so the visual stacking is preserved.
  auto* previousAnimation = state->currentAnimation;
  auto previousFrameRate = state->currentFrameRate;
  state->currentFrameRate = legacy->frameRate;
  // The composition animation is ensured BEFORE the layer loop: layers convert their effects
  // (filter channels) and shape groups (group transform channels) inside ConvertLayer, and a
  // null currentAnimation there silently dropped the first layer's animated channels.
  auto* animation = EnsureCompositionAnimation(state, legacy);
  state->currentAnimation = animation;
  for (auto it = legacy->layers.rbegin(); it != legacy->layers.rend(); ++it) {
    auto* legacyLayer = *it;
    auto* child = ConvertLayer(state, legacyLayer, legacy->frameRate);
    if (child != nullptr) {
      ApplyParentedStaticMatrix(legacyLayer, child);
      // Motion blur samples the layer's own transform between frame N-1 and N. The legacy
      // renderer ignores the flag entirely on 3D layers (FilterRenderer only applies it when
      // transform3D is null), so carry that condition into the migrated flag.
      child->motionBlur = legacyLayer->motionBlur && legacyLayer->transform3D == nullptr;
      composition->layers.push_back(child);
      // P3-5: migrate this layer's animated channels into the composition animation. Shape
      // groups converted inside the layer append their channels to the same animation.
      MigrateLayerAnimation(state, legacyLayer, animation, legacy->frameRate);
    }
  }
  state->currentAnimation = previousAnimation;
  state->currentFrameRate = previousFrameRate;
  // Mask paths must run before the layer filters to match the legacy draw order; the wrapper
  // adds an inner layer for every layer that carries both (see WrapMaskedFilterLayers).
  for (auto* layer : composition->layers) {
    WrapMaskedFilterLayers(state->document, layer);
  }
  // Legacy track mattes (spec 6.4): the matted layer consumes its trackMatteLayer as an
  // alpha/luminance mask. The matte source converts as a regular layer - keeping it in the
  // composition's layer list preserves the legacy sibling coordinate space, and the renderer
  // suppresses its own drawing once the mask is attached (maskOwner). The reference resolves by
  // the deterministic legacy target id.
  for (auto* legacyLayer : legacy->layers) {
    if (legacyLayer->trackMatteType == pag::TrackMatteType::None ||
        legacyLayer->trackMatteLayer == nullptr) {
      continue;
    }
    auto* matted = state->document->findNode<Layer>(LegacyLayerTargetId(legacyLayer));
    auto* source =
        state->document->findNode<Layer>(LegacyLayerTargetId(legacyLayer->trackMatteLayer));
    if (matted == nullptr || source == nullptr) {
      state->warn(PAGExportWarning::UnsupportedColorSource, "unresolved track matte");
      continue;
    }
    matted->mask = source;
    switch (legacyLayer->trackMatteType) {
      case pag::TrackMatteType::Alpha:
        matted->maskType = MaskType::Alpha;
        break;
      case pag::TrackMatteType::AlphaInverted:
        matted->maskType = MaskType::AlphaInverted;
        break;
      case pag::TrackMatteType::Luma:
        matted->maskType = MaskType::Luminance;
        break;
      case pag::TrackMatteType::LumaInverted:
        matted->maskType = MaskType::LuminanceInverted;
        break;
      case pag::TrackMatteType::None:
        break;
    }
  }
  // Displacement map layer references resolve now that every layer of this composition has a
  // converted node (the reference targets a sibling layer by its deterministic legacy id).
  for (auto& pending : state->pendingDisplacementMaps) {
    auto* mapLayer = state->document->findNode<Layer>(LegacyLayerTargetId(pending.second));
    if (mapLayer != nullptr) {
      pending.first->displacementMapLayer = mapLayer;
    } else {
      state->warn(PAGExportWarning::UnsupportedColorSource, "unresolved displacement map layer");
    }
  }
  state->pendingDisplacementMaps.clear();

  // Composition-scoped animations (spec 5.4) auto-play in the instance. The attachment runs
  // AFTER the layer loop: EnsureCompositionAnimation creates the animation lazily while the
  // layers convert, so looking it up before the loop would always miss it and the runtime
  // would never spawn the composition timeline.
  auto animIt = state->compositionAnimations.find(legacy);
  if (animIt != state->compositionAnimations.end()) {
    composition->animations.push_back(animIt->second);
  }
  // The wrapper layer is stored on the composition through the caller's layer conversion;
  // the composition itself only holds the width/height for now, layers attach via Layer.
  (void)parentFrameRate;
  state->currentComposition = previousComposition;
  return composition;
}

// Maps the legacy Transform2D static values onto the PAGX Layer's decomposed fields
// (spec 6.2): anchor/position/scale/rotation map one-to-one, opacity becomes alpha.
void ConvertTransform2D(ConvertState* state, pag::Transform2D* transform, Layer* layer,
                        pag::Frame startFrame) {
  if (transform == nullptr) {
    return;
  }
  bool animated = false;
  auto anchor = PropertyValueAtStart(transform->anchorPoint, startFrame, &animated);
  layer->anchor = {anchor.x, anchor.y};
  if (animated) {
    state->warn(PAGExportWarning::AnimatedContentSkipped, "animated anchor");
  }
  // Position: the separated x/y properties win over the point property when present.
  if (transform->xPosition != nullptr) {
    layer->x = PropertyValueAtStart(transform->xPosition, startFrame, nullptr);
  } else if (transform->position != nullptr) {
    auto position = PropertyValueAtStart(transform->position, startFrame, nullptr);
    layer->x = position.x;
    layer->y = position.y;
  }
  auto scale = PropertyValueAtStart(transform->scale, startFrame, nullptr);
  layer->scale = {scale.x, scale.y};
  layer->rotation = PropertyValueAtStart(transform->rotation, startFrame, nullptr);
  auto opacity = PropertyValueAtStart(transform->opacity, startFrame, nullptr);
  layer->alpha = opacity / 255.0f;
}

// Converts legacy layer styles into PAGX style nodes. The GradientOverlay style maps to the
// GradientOverlayStyle node: the gradient rides a shared Gradient resource built with neutral
// unit geometry, because the renderer recomputes the real geometry from the style's
// angle/scale/offset each frame exactly like the legacy GradientOverlayFilter derives it from
// the content image size. The gradient colors, fill type and blend mode are static-only
// (animatable values report an issue); the remaining animated properties join the composition
// animation as channels. Other style types report an issue until their rounds land.
void ConvertLayerStyles(ConvertState* state, pag::Layer* legacyLayer, Layer* layer) {
  for (auto* style : legacyLayer->layerStyles) {
    if (style == nullptr) {
      continue;
    }
    if (style->type() == pag::LayerStyleType::DropShadow) {
      auto* legacy = static_cast<pag::DropShadowStyle*>(style);
      auto startFrame = legacyLayer->startTime;
      auto shadow = state->document->makeNode<DropShadowStyle>("pag-legacy-drop-shadow-" +
                                                               std::to_string(style->uniqueID));
      auto distance = PropertyValueAtStart(legacy->distance, startFrame, nullptr);
      if (distance > 0.0f) {
        auto angle = PropertyValueAtStart(legacy->angle, startFrame, nullptr);
        auto radians = pag::DegreesToRadians(angle - 180.0f);
        shadow->offsetX = cosf(radians) * distance;
        shadow->offsetY = -sinf(radians) * distance;
      }
      auto size = PropertyValueAtStart(legacy->size, startFrame, nullptr);
      auto spread = PropertyValueAtStart(legacy->spread, startFrame, nullptr);
      // The node stores the pre-spread blur radius (half the legacy size): the renderer splits
      // it into the solid core and the blur falloff from the spread, which keeps the size
      // recoverable at every spread value (a baked size*(1-spread)/2 blur would lose it at
      // spread 1, where the shadow is a pure solid silhouette).
      shadow->blurX = size / 2.0f;
      shadow->blurY = shadow->blurX;
      shadow->spread = spread * 100.0f;
      auto color = PropertyValueAtStart(legacy->color, startFrame, nullptr);
      auto opacity = PropertyValueAtStart(legacy->opacity, startFrame, nullptr);
      shadow->color = ConvertColor(color);
      shadow->color.alpha = opacity / 255.0f;
      shadow->blendMode =
          ConvertBlendMode(PropertyValueAtStart(legacy->blendMode, startFrame, nullptr));
      shadow->showBehindLayer = true;
      layer->styles.push_back(shadow);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = shadow->id;
        MigrateDropShadowStyleAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (style->type() == pag::LayerStyleType::GradientOverlay) {
      auto* legacy = static_cast<pag::GradientOverlayStyle*>(style);
      auto startFrame = legacyLayer->startTime;
      auto overlay = state->document->makeNode<GradientOverlayStyle>(
          "pag-legacy-gradient-overlay-" + std::to_string(style->uniqueID));
      overlay->alpha = PropertyValueAtStart(legacy->opacity, startFrame, nullptr) / 255.0f;
      overlay->angle = PropertyValueAtStart(legacy->angle, startFrame, nullptr);
      auto fillType = PropertyValueAtStart(legacy->style, startFrame, nullptr);
      switch (fillType) {
        case pag::GradientFillType::Radial:
          overlay->overlayType = GradientOverlayType::Radial;
          break;
        case pag::GradientFillType::Angle:
          overlay->overlayType = GradientOverlayType::Angle;
          break;
        case pag::GradientFillType::Reflected:
          overlay->overlayType = GradientOverlayType::Reflected;
          break;
        case pag::GradientFillType::Linear:
        case pag::GradientFillType::Diamond:
          overlay->overlayType = GradientOverlayType::Linear;
          break;
      }
      overlay->reverse = PropertyValueAtStart(legacy->reverse, startFrame, nullptr);
      overlay->alignWithLayer = PropertyValueAtStart(legacy->alignWithLayer, startFrame, nullptr);
      overlay->scale = PropertyValueAtStart(legacy->scale, startFrame, nullptr);
      auto offset = PropertyValueAtStart(legacy->offset, startFrame, nullptr);
      overlay->offsetX = offset.x;
      overlay->offsetY = offset.y;
      overlay->blendMode =
          ConvertBlendMode(PropertyValueAtStart(legacy->blendMode, startFrame, nullptr));
      auto colors = PropertyValueAtStart(legacy->colors, startFrame, nullptr);
      overlay->gradient = static_cast<Gradient*>(ConvertGradientColorSource(
          state, fillType, pag::Point{0.0f, 0.0f}, pag::Point{1.0f, 0.0f}, colors));
      layer->styles.push_back(overlay);
      if (fillType == pag::GradientFillType::Diamond) {
        state->warn(PAGExportWarning::UnsupportedColorSource,
                    "diamond gradient overlay approximated as linear");
      }
      if (legacy->colors != nullptr && legacy->colors->animatable()) {
        state->warn(PAGExportWarning::UnsupportedColorSource, "animated gradient overlay colors");
      }
      if (legacy->style != nullptr && legacy->style->animatable()) {
        state->warn(PAGExportWarning::UnsupportedColorSource,
                    "animated gradient overlay fill type");
      }
      if (legacy->blendMode != nullptr && legacy->blendMode->animatable()) {
        state->warn(PAGExportWarning::UnsupportedColorSource,
                    "animated gradient overlay blend mode");
      }
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = overlay->id;
        MigrateGradientOverlayStyleAnimation(legacy, state->currentFrameRate, state->document,
                                             object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (style->type() == pag::LayerStyleType::OuterGlow) {
      auto* legacy = static_cast<pag::OuterGlowStyle*>(style);
      auto startFrame = legacyLayer->startTime;
      auto glow = state->document->makeNode<OuterGlowStyle>("pag-legacy-outer-glow-" +
                                                            std::to_string(style->uniqueID));
      glow->color = ConvertColor(PropertyValueAtStart(legacy->color, startFrame, nullptr));
      glow->alpha = PropertyValueAtStart(legacy->opacity, startFrame, nullptr) / 255.0f;
      glow->size = PropertyValueAtStart(legacy->size, startFrame, nullptr);
      glow->spread = PropertyValueAtStart(legacy->spread, startFrame, nullptr) * 100.0f;
      glow->range = PropertyValueAtStart(legacy->range, startFrame, nullptr) * 100.0f;
      glow->blendMode =
          ConvertBlendMode(PropertyValueAtStart(legacy->blendMode, startFrame, nullptr));
      layer->styles.push_back(glow);
      // The legacy renderer only reads the solid color, spread, size and range: the gradient
      // color type, noise and jitter inputs never reach its shader, so the migrated render
      // degrades exactly the way the legacy one does.
      if (PropertyValueAtStart(legacy->colorType, startFrame, nullptr) ==
          pag::GlowColorType::Gradient) {
        state->warn(PAGExportWarning::UnsupportedColorSource,
                    "gradient outer glow approximated as solid color");
      }
      if (legacy->blendMode != nullptr && legacy->blendMode->animatable()) {
        state->warn(PAGExportWarning::UnsupportedColorSource, "animated outer glow blend mode");
      }
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = glow->id;
        MigrateOuterGlowStyleAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (style->type() == pag::LayerStyleType::Stroke) {
      auto* legacy = static_cast<pag::StrokeStyle*>(style);
      auto startFrame = legacyLayer->startTime;
      auto stroke = state->document->makeNode<StrokeLayerStyle>("pag-legacy-stroke-" +
                                                                std::to_string(style->uniqueID));
      stroke->color = ConvertColor(PropertyValueAtStart(legacy->color, startFrame, nullptr));
      stroke->alpha = PropertyValueAtStart(legacy->opacity, startFrame, nullptr) / 255.0f;
      stroke->size = PropertyValueAtStart(legacy->size, startFrame, nullptr);
      // The legacy and PAGX stroke position enums order their values differently (legacy:
      // Outside/Inside/Center, PAGX: Outside/Center/Inside), so map by name rather than value.
      switch (PropertyValueAtStart(legacy->position, startFrame, nullptr)) {
        case pag::StrokePosition::Center:
          stroke->position = StrokePosition::Center;
          break;
        case pag::StrokePosition::Inside:
          stroke->position = StrokePosition::Inside;
          break;
        case pag::StrokePosition::Outside:
        default:
          stroke->position = StrokePosition::Outside;
          break;
      }
      stroke->blendMode =
          ConvertBlendMode(PropertyValueAtStart(legacy->blendMode, startFrame, nullptr));
      layer->styles.push_back(stroke);
      if (legacy->blendMode != nullptr && legacy->blendMode->animatable()) {
        state->warn(PAGExportWarning::UnsupportedColorSource, "animated stroke blend mode");
      }
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = stroke->id;
        MigrateStrokeStyleAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else {
      state->warn(PAGExportWarning::UnsupportedColorSource, "unsupported layer style");
    }
  }
}

// Converts legacy layer effects into PAGX filters. The FastBlur effect maps to BlurFilter
// (blurriness becomes blurX/blurY per the blur direction, repeatEdgePixels selects the tile
// mode), and the Glow, Mosaic, RadialBlur, CornerPin, Bulge, MotionTile, LevelsIndividual,
// HueSaturation, BrightnessContrast and DisplacementMap effects map to their filter nodes
// (animated properties join the composition animation). Other effect types report an issue
// until their phase-3 filters land.
void ConvertLayerEffects(ConvertState* state, pag::Layer* legacyLayer, Layer* layer) {
  for (auto* effect : legacyLayer->effects) {
    if (effect == nullptr) {
      continue;
    }
    if (effect->type() == pag::EffectType::DisplacementMap) {
      auto* legacy = static_cast<pag::DisplacementMapEffect*>(effect);
      auto* displacement = state->document->makeNode<DisplacementMapFilter>(
          "pag-legacy-displacement-" + std::to_string(legacy->uniqueID));
      displacement->useForHorizontalDisplacement =
          static_cast<DisplacementMapSource>(PropertyValueAtStart(
              legacy->useForHorizontalDisplacement, legacyLayer->startTime, nullptr));
      displacement->maxHorizontalDisplacement =
          PropertyValueAtStart(legacy->maxHorizontalDisplacement, legacyLayer->startTime, nullptr);
      displacement->useForVerticalDisplacement =
          static_cast<DisplacementMapSource>(PropertyValueAtStart(
              legacy->useForVerticalDisplacement, legacyLayer->startTime, nullptr));
      displacement->maxVerticalDisplacement =
          PropertyValueAtStart(legacy->maxVerticalDisplacement, legacyLayer->startTime, nullptr);
      displacement->displacementMapBehavior = static_cast<DisplacementMapBehavior>(
          PropertyValueAtStart(legacy->displacementMapBehavior, legacyLayer->startTime, nullptr));
      displacement->edgeBehavior =
          PropertyValueAtStart(legacy->edgeBehavior, legacyLayer->startTime, nullptr) != 0;
      displacement->expandOutput =
          PropertyValueAtStart(legacy->expandOutput, legacyLayer->startTime, nullptr) != 0;
      layer->filters.push_back(displacement);
      // The map layer reference resolves after the whole composition converts (the map layer
      // may come later in the list); track it for the post-pass next to the track mattes.
      if (legacy->displacementMapLayer != nullptr) {
        state->pendingDisplacementMaps.push_back({displacement, legacy->displacementMapLayer});
      }
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = displacement->id;
        MigrateDisplacementMapEffectAnimation(legacy, state->currentFrameRate, state->document,
                                              object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::BrightnessContrast) {
      auto* legacy = static_cast<pag::BrightnessContrastEffect*>(effect);
      auto* bc = state->document->makeNode<BrightnessContrastFilter>(
          "pag-legacy-brightness-" + std::to_string(legacy->uniqueID));
      bc->brightness = PropertyValueAtStart(legacy->brightness, legacyLayer->startTime, nullptr);
      bc->contrast = PropertyValueAtStart(legacy->contrast, legacyLayer->startTime, nullptr);
      bc->useOldVersion =
          PropertyValueAtStart(legacy->useOldVersion, legacyLayer->startTime, nullptr) != 0;
      layer->filters.push_back(bc);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = bc->id;
        MigrateBrightnessContrastEffectAnimation(legacy, state->currentFrameRate, state->document,
                                                 object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::HueSaturation) {
      auto* legacy = static_cast<pag::HueSaturationEffect*>(effect);
      auto* hs = state->document->makeNode<HueSaturationFilter>("pag-legacy-huesat-" +
                                                                std::to_string(legacy->uniqueID));
      // The legacy stores per-channel-control slots but its renderer only consumes the
      // selected slot, so the migration flattens to the selected values.
      auto channelControl = static_cast<int>(legacy->channelControl);
      if (channelControl >= 0 && channelControl < static_cast<int>(legacy->hue.size())) {
        hs->hue = legacy->hue[channelControl];
        hs->saturation = legacy->saturation[channelControl];
        hs->lightness = legacy->lightness[channelControl];
      }
      hs->colorize = legacy->colorize;
      hs->colorizeHue = PropertyValueAtStart(legacy->colorizeHue, legacyLayer->startTime, nullptr);
      hs->colorizeSaturation =
          PropertyValueAtStart(legacy->colorizeSaturation, legacyLayer->startTime, nullptr);
      hs->colorizeLightness =
          PropertyValueAtStart(legacy->colorizeLightness, legacyLayer->startTime, nullptr);
      layer->filters.push_back(hs);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = hs->id;
        MigrateHueSaturationEffectAnimation(legacy, state->currentFrameRate, state->document,
                                            object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::LevelsIndividual) {
      auto* legacy = static_cast<pag::LevelsIndividualEffect*>(effect);
      auto* levels = state->document->makeNode<LevelsIndividualFilter>(
          "pag-legacy-levels-" + std::to_string(legacy->uniqueID));
      levels->inputBlack =
          PropertyValueAtStart(legacy->inputBlack, legacyLayer->startTime, nullptr);
      levels->inputWhite =
          PropertyValueAtStart(legacy->inputWhite, legacyLayer->startTime, nullptr);
      levels->gamma = PropertyValueAtStart(legacy->gamma, legacyLayer->startTime, nullptr);
      levels->outputBlack =
          PropertyValueAtStart(legacy->outputBlack, legacyLayer->startTime, nullptr);
      levels->outputWhite =
          PropertyValueAtStart(legacy->outputWhite, legacyLayer->startTime, nullptr);
      levels->redInputBlack =
          PropertyValueAtStart(legacy->redInputBlack, legacyLayer->startTime, nullptr);
      levels->redInputWhite =
          PropertyValueAtStart(legacy->redInputWhite, legacyLayer->startTime, nullptr);
      levels->redGamma = PropertyValueAtStart(legacy->redGamma, legacyLayer->startTime, nullptr);
      levels->redOutputBlack =
          PropertyValueAtStart(legacy->redOutputBlack, legacyLayer->startTime, nullptr);
      levels->redOutputWhite =
          PropertyValueAtStart(legacy->redOutputWhite, legacyLayer->startTime, nullptr);
      levels->greenInputBlack =
          PropertyValueAtStart(legacy->greenInputBlack, legacyLayer->startTime, nullptr);
      levels->greenInputWhite =
          PropertyValueAtStart(legacy->greenInputWhite, legacyLayer->startTime, nullptr);
      levels->greenGamma =
          PropertyValueAtStart(legacy->greenGamma, legacyLayer->startTime, nullptr);
      levels->greenOutputBlack =
          PropertyValueAtStart(legacy->greenOutputBlack, legacyLayer->startTime, nullptr);
      levels->greenOutputWhite =
          PropertyValueAtStart(legacy->greenOutputWhite, legacyLayer->startTime, nullptr);
      levels->blueInputBlack =
          PropertyValueAtStart(legacy->blueInputBlack, legacyLayer->startTime, nullptr);
      levels->blueInputWhite =
          PropertyValueAtStart(legacy->blueInputWhite, legacyLayer->startTime, nullptr);
      levels->blueGamma = PropertyValueAtStart(legacy->blueGamma, legacyLayer->startTime, nullptr);
      levels->blueOutputBlack =
          PropertyValueAtStart(legacy->blueOutputBlack, legacyLayer->startTime, nullptr);
      levels->blueOutputWhite =
          PropertyValueAtStart(legacy->blueOutputWhite, legacyLayer->startTime, nullptr);
      layer->filters.push_back(levels);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = levels->id;
        MigrateLevelsIndividualEffectAnimation(legacy, state->currentFrameRate, state->document,
                                               object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::MotionTile) {
      auto* legacy = static_cast<pag::MotionTileEffect*>(effect);
      auto* tile = state->document->makeNode<MotionTileFilter>("pag-legacy-motiontile-" +
                                                               std::to_string(legacy->uniqueID));
      auto center = PropertyValueAtStart(legacy->tileCenter, legacyLayer->startTime, nullptr);
      tile->tileCenter = {center.x, center.y};
      tile->tileWidth = PropertyValueAtStart(legacy->tileWidth, legacyLayer->startTime, nullptr);
      tile->tileHeight = PropertyValueAtStart(legacy->tileHeight, legacyLayer->startTime, nullptr);
      tile->outputWidth =
          PropertyValueAtStart(legacy->outputWidth, legacyLayer->startTime, nullptr);
      tile->outputHeight =
          PropertyValueAtStart(legacy->outputHeight, legacyLayer->startTime, nullptr);
      tile->mirrorEdges =
          PropertyValueAtStart(legacy->mirrorEdges, legacyLayer->startTime, nullptr) != 0;
      tile->phase = PropertyValueAtStart(legacy->phase, legacyLayer->startTime, nullptr);
      tile->horizontalPhaseShift =
          PropertyValueAtStart(legacy->horizontalPhaseShift, legacyLayer->startTime, nullptr) != 0;
      layer->filters.push_back(tile);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = tile->id;
        MigrateMotionTileEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::Bulge) {
      auto* legacy = static_cast<pag::BulgeEffect*>(effect);
      auto* bulge = state->document->makeNode<BulgeFilter>("pag-legacy-bulge-" +
                                                           std::to_string(legacy->uniqueID));
      bulge->horizontalRadius =
          PropertyValueAtStart(legacy->horizontalRadius, legacyLayer->startTime, nullptr);
      bulge->verticalRadius =
          PropertyValueAtStart(legacy->verticalRadius, legacyLayer->startTime, nullptr);
      auto center = PropertyValueAtStart(legacy->bulgeCenter, legacyLayer->startTime, nullptr);
      bulge->bulgeCenter = {center.x, center.y};
      bulge->bulgeHeight =
          PropertyValueAtStart(legacy->bulgeHeight, legacyLayer->startTime, nullptr);
      bulge->taperRadius =
          PropertyValueAtStart(legacy->taperRadius, legacyLayer->startTime, nullptr);
      bulge->pinning = PropertyValueAtStart(legacy->pinning, legacyLayer->startTime, nullptr) != 0;
      layer->filters.push_back(bulge);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = bulge->id;
        MigrateBulgeEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::CornerPin) {
      auto* legacy = static_cast<pag::CornerPinEffect*>(effect);
      auto* cornerPin = state->document->makeNode<CornerPinFilter>(
          "pag-legacy-cornerpin-" + std::to_string(legacy->uniqueID));
      auto upperLeft = PropertyValueAtStart(legacy->upperLeft, legacyLayer->startTime, nullptr);
      auto upperRight = PropertyValueAtStart(legacy->upperRight, legacyLayer->startTime, nullptr);
      auto lowerLeft = PropertyValueAtStart(legacy->lowerLeft, legacyLayer->startTime, nullptr);
      auto lowerRight = PropertyValueAtStart(legacy->lowerRight, legacyLayer->startTime, nullptr);
      cornerPin->upperLeft = {upperLeft.x, upperLeft.y};
      cornerPin->upperRight = {upperRight.x, upperRight.y};
      cornerPin->lowerLeft = {lowerLeft.x, lowerLeft.y};
      cornerPin->lowerRight = {lowerRight.x, lowerRight.y};
      layer->filters.push_back(cornerPin);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = cornerPin->id;
        MigrateCornerPinEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::RadialBlur) {
      auto* legacy = static_cast<pag::RadialBlurEffect*>(effect);
      auto* radial = state->document->makeNode<RadialBlurFilter>("pag-legacy-radial-" +
                                                                 std::to_string(legacy->uniqueID));
      radial->amount = PropertyValueAtStart(legacy->amount, legacyLayer->startTime, nullptr);
      auto center = PropertyValueAtStart(legacy->center, legacyLayer->startTime, nullptr);
      radial->center = {center.x, center.y};
      radial->mode = static_cast<RadialBlurMode>(
          PropertyValueAtStart(legacy->mode, legacyLayer->startTime, nullptr));
      radial->antialias = static_cast<RadialBlurAntialias>(
          PropertyValueAtStart(legacy->antialias, legacyLayer->startTime, nullptr));
      layer->filters.push_back(radial);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = radial->id;
        MigrateRadialBlurEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::Mosaic) {
      auto* legacy = static_cast<pag::MosaicEffect*>(effect);
      auto* mosaic = state->document->makeNode<MosaicFilter>("pag-legacy-mosaic-" +
                                                             std::to_string(legacy->uniqueID));
      mosaic->horizontalBlocks = static_cast<float>(
          PropertyValueAtStart(legacy->horizontalBlocks, legacyLayer->startTime, nullptr));
      mosaic->verticalBlocks = static_cast<float>(
          PropertyValueAtStart(legacy->verticalBlocks, legacyLayer->startTime, nullptr));
      mosaic->sharpColors =
          PropertyValueAtStart(legacy->sharpColors, legacyLayer->startTime, nullptr) != 0;
      layer->filters.push_back(mosaic);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = mosaic->id;
        MigrateMosaicEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::Glow) {
      auto* legacy = static_cast<pag::GlowEffect*>(effect);
      auto* glow = state->document->makeNode<GlowFilter>("pag-legacy-glow-" +
                                                         std::to_string(legacy->uniqueID));
      glow->glowThreshold =
          PropertyValueAtStart(legacy->glowThreshold, legacyLayer->startTime, nullptr);
      glow->glowRadius = PropertyValueAtStart(legacy->glowRadius, legacyLayer->startTime, nullptr);
      glow->glowIntensity =
          PropertyValueAtStart(legacy->glowIntensity, legacyLayer->startTime, nullptr);
      layer->filters.push_back(glow);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = glow->id;
        MigrateGlowEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else if (effect->type() == pag::EffectType::FastBlur) {
      auto* legacy = static_cast<pag::FastBlurEffect*>(effect);
      auto* blur = state->document->makeNode<BlurFilter>("pag-legacy-blur-" +
                                                         std::to_string(legacy->uniqueID));
      auto blurriness = PropertyValueAtStart(legacy->blurriness, legacyLayer->startTime, nullptr);
      auto direction =
          PropertyValueAtStart(legacy->blurDimensions, legacyLayer->startTime, nullptr);
      // The legacy GaussianBlurFilter divides blurriness by 2 before passing to tgfx (see
      // src/rendering/filters/gaussianblur/GaussianBlurFilter.cpp), and repeatEdgePixels maps
      // to Clamp (not Repeat) per the same implementation.
      auto radius = blurriness / 2.0f;
      blur->blurX = direction == pag::BlurDimensionsDirection::Vertical ? 0.0f : radius;
      blur->blurY = direction == pag::BlurDimensionsDirection::Horizontal ? 0.0f : radius;
      auto repeatEdge =
          PropertyValueAtStart(legacy->repeatEdgePixels, legacyLayer->startTime, nullptr);
      blur->tileMode = repeatEdge ? TileMode::Clamp : TileMode::Decal;
      if (legacy->repeatEdgePixels->animatable()) {
        state->warn(PAGExportWarning::UnsupportedColorSource,
                    "animated blur edge pixels approximated as static");
      }
      layer->filters.push_back(blur);
      if (state->currentAnimation != nullptr) {
        auto* object = state->document->makeNode<AnimationObject>();
        object->target = blur->id;
        MigrateFastBlurEffectAnimation(legacy, state->currentFrameRate, state->document, object);
        if (!object->channels.empty()) {
          state->currentAnimation->objects.push_back(object);
        }
      }
    } else {
      state->warn(PAGExportWarning::UnsupportedColorSource, "unsupported layer effect");
    }
  }
}

// Layer masks (spec 7.6): every legacy MaskData entry becomes a MaskPath on the PAGX layer.
// Static fields take their content-start values; an animated mask path rides the "path" channel
// (spec 6.1) with key times shifted onto the composition clock by the layer's startTime, the
// same content-to-composition mapping the visibility windows use.
void ConvertLayerMasks(ConvertState* state, pag::Layer* legacyLayer, Layer* layer) {
  if (legacyLayer->masks.empty()) {
    return;
  }
  auto maskIndex = 0;
  for (auto* legacyMask : legacyLayer->masks) {
    if (legacyMask == nullptr) {
      continue;
    }
    auto targetId = LegacyLayerTargetId(legacyLayer) + "-mask-" + std::to_string(maskIndex);
    maskIndex++;
    auto* maskPath = state->document->makeNode<MaskPath>(targetId);
    bool pathAnimated = false;
    auto startPath =
        PropertyValueAtStart(legacyMask->maskPath, legacyLayer->startTime, &pathAnimated);
    if (startPath != nullptr) {
      maskPath->path = ConvertLegacyPathData(state->document, *startPath, targetId + "-shape");
    }
    maskPath->maskMode = static_cast<MaskMode>(static_cast<int>(legacyMask->maskMode));
    maskPath->inverted = legacyMask->inverted;
    auto feather = PropertyValueAtStart(legacyMask->maskFeather, legacyLayer->startTime, nullptr);
    maskPath->feather = {feather.x, feather.y};
    auto opacity = PropertyValueAtStart(legacyMask->maskOpacity, legacyLayer->startTime, nullptr);
    maskPath->opacity = opacity / 255.0f;
    bool expansionAnimated = false;
    maskPath->expansion =
        PropertyValueAtStart(legacyMask->maskExpansion, legacyLayer->startTime, &expansionAnimated);
    layer->maskPaths.push_back(maskPath);
    if (state->currentAnimation != nullptr && (pathAnimated || expansionAnimated)) {
      auto* object = state->document->makeNode<AnimationObject>();
      object->target = targetId;
      if (pathAnimated) {
        MigratePathDataChannel(legacyMask->maskPath, "path", targetId, state->document, object);
      }
      // The renderer rebuilds the combined mask geometry on every expansion write (see
      // PathMaskRuntimeTarget), the same way a path channel does.
      if (expansionAnimated) {
        MigrateMaskExpansionAnimation(legacyMask->maskExpansion, state->document, object);
      }
      if (!object->channels.empty()) {
        state->currentAnimation->objects.push_back(object);
      }
    }
  }
  // The legacy renderer switches the whole layer to pag::FeatherMask as soon as one mask carries a
  // feather or a non-opaque opacity, and that mask's bounds start at the layer origin, so mask
  // parts at negative coordinates were clipped (a legacy defect the migration does not
  // reproduce).
  bool featherMode = false;
  for (auto* mask : layer->maskPaths) {
    if (!pag::FloatNearlyEqual(mask->feather.x, 0.0f) ||
        !pag::FloatNearlyEqual(mask->feather.y, 0.0f) || mask->opacity < 1.0f) {
      featherMode = true;
      break;
    }
  }
  if (featherMode) {
    for (auto* mask : layer->maskPaths) {
      if (mask->path == nullptr) {
        continue;
      }
      auto bounds = mask->path->getBounds();
      if (bounds.x < 0.0f || bounds.y < 0.0f) {
        state->warn(PAGExportWarning::LegacyMaskClipped,
                    "the legacy feather mask clipped the part of this mask that reaches beyond "
                    "the layer origin; the migrated mask keeps it visible");
        break;
      }
    }
  }
}

// The legacy renderer clips a vector composition's content to the composition rect
// (RenderVectorComposition and PAGComposition::draw both save a clip of its size) before the
// layer's effects and styles apply, so their output can still reach past it. A PAGX scrollRect
// clips the layer's visible output instead, so a layer with filters or styles mounts the
// composition on a clipped child layer and keeps them on the outer one, which takes the
// composition size as its legacy bounds; a plain layer clips itself. The child's id derives from
// the outer layer's ("<id>-content") so the legacy composition accessors (time lock, duration,
// audio) can still locate the mounted composition.
static void ClipCompositionContent(ConvertState* state, Layer* layer) {
  if (layer->filters.empty() && layer->styles.empty()) {
    layer->clipToBounds = true;
    return;
  }
  auto* mount = state->document->makeNode<Layer>(layer->id + "-content");
  mount->composition = layer->composition;
  mount->startTime = layer->startTime;
  mount->clipToBounds = true;
  layer->composition = nullptr;
  layer->startTime = 0.0f;
  layer->width = mount->composition->width;
  layer->height = mount->composition->height;
  layer->children.push_back(mount);
}

// Legacy image layers are replaced with the image's own scale mode: the layer fill rule first,
// then the file's per-editable-index table, then LetterBox (PAGImageLayer::getDefaultScaleMode).
// The migrated pattern must carry that mode, otherwise a replaced image would be drawn with the
// authored bitmap's crop mapping instead of the legacy fit.
static ScaleMode LegacyImageScaleMode(pag::File* file, pag::ImageLayer* imageLayer) {
  auto mode = pag::PAGScaleMode::LetterBox;
  if (imageLayer->imageFillRule != nullptr) {
    mode = imageLayer->imageFillRule->scaleMode;
  } else if (file != nullptr && file->editableImages != nullptr &&
             file->imageScaleModes != nullptr) {
    auto index = file->getEditableIndex(imageLayer);
    auto iter = std::find(file->editableImages->begin(), file->editableImages->end(), index);
    if (iter != file->editableImages->end()) {
      auto distance = static_cast<size_t>(std::distance(file->editableImages->begin(), iter));
      if (distance < file->imageScaleModes->size()) {
        mode = file->imageScaleModes->at(distance);
      }
    }
  }
  switch (mode) {
    case pag::PAGScaleMode::None:
      return ScaleMode::None;
    case pag::PAGScaleMode::Stretch:
      return ScaleMode::Stretch;
    case pag::PAGScaleMode::Zoom:
      return ScaleMode::Zoom;
    case pag::PAGScaleMode::LetterBox:
      break;
  }
  return ScaleMode::LetterBox;
}

Layer* ConvertLayer(ConvertState* state, pag::Layer* legacyLayer, float parentFrameRate) {
  if (legacyLayer == nullptr) {
    return nullptr;
  }
  switch (legacyLayer->type()) {
    case pag::LayerType::PreCompose: {
      auto* legacy = static_cast<pag::PreComposeLayer*>(legacyLayer);
      auto* layer = state->document->makeNode<Layer>(LegacyLayerTargetId(legacyLayer));
      layer->name = legacyLayer->name;
      layer->visible = legacyLayer->isActive;
      layer->blendMode = ConvertBlendMode(legacyLayer->blendMode);
      ConvertTransform2D(state, legacyLayer->transform, layer, legacyLayer->startTime);
      Composition* composition = nullptr;
      if (legacy->composition != nullptr) {
        if (legacy->composition->type() == pag::CompositionType::Vector) {
          composition = ConvertComposition(
              state, static_cast<pag::VectorComposition*>(legacy->composition), parentFrameRate);
        } else if (legacy->composition->type() == pag::CompositionType::Video ||
                   legacy->composition->type() == pag::CompositionType::Bitmap) {
          // Sequence compositions (spec 3.3): frames migrate into ImageTable entries.
          composition = ConvertSequenceComposition(state, legacy->composition);
        }
      }
      if (composition != nullptr) {
        layer->composition = composition;
        // Time-lock mount (spec 6.3): the legacy mapping
        // compositionFrame = (parentFrame - compositionStartTime) * (childRate / parentRate)
        // only converts between the two frame grids; in seconds it is
        // childTime = parentTime - compositionStartTime / parentRate, so the lock carries the
        // start offset with a unit scale (the PAGX clocks are in seconds). The legacy layer
        // stretch is not consumed by the legacy renderer (PreComposeLayer::getCompositionFrame
        // ignores it), so it does not scale the child clock either.
        if (parentFrameRate > 0.0f) {
          layer->startTime = static_cast<float>(legacy->compositionStartTime) / parentFrameRate;
        }
      }
      // The legacy renderer applies layer effects to precompose layers the same way (e.g. a
      // HueSaturation over a nested composition).
      ConvertLayerEffects(state, legacyLayer, layer);
      ConvertLayerStyles(state, legacyLayer, layer);
      ConvertLayerMasks(state, legacyLayer, layer);
      if (composition != nullptr && legacy->composition->type() == pag::CompositionType::Vector) {
        ClipCompositionContent(state, layer);
      }
      return layer;
    }
    case pag::LayerType::Solid: {
      auto* legacy = static_cast<pag::SolidLayer*>(legacyLayer);
      auto* layer = state->document->makeNode<Layer>(LegacyLayerTargetId(legacyLayer));
      layer->name = legacyLayer->name;
      layer->visible = legacyLayer->isActive;
      layer->blendMode = ConvertBlendMode(legacyLayer->blendMode);
      ConvertTransform2D(state, legacyLayer->transform, layer, legacyLayer->startTime);
      auto* rect = state->document->makeNode<Rectangle>();
      rect->size = {static_cast<float>(legacy->width), static_cast<float>(legacy->height)};
      rect->position = {static_cast<float>(legacy->width) / 2.0f,
                        static_cast<float>(legacy->height) / 2.0f};
      layer->contents.push_back(rect);
      auto* fill = state->document->makeNode<Fill>();
      auto* solid = state->document->makeNode<SolidColor>();
      solid->color = ConvertColor(legacy->solidColor);
      fill->color = solid;
      layer->contents.push_back(fill);
      // The legacy renderer applies layer effects and styles to solid layers the same as every
      // other layer type.
      ConvertLayerEffects(state, legacyLayer, layer);
      ConvertLayerStyles(state, legacyLayer, layer);
      ConvertLayerMasks(state, legacyLayer, layer);
      return layer;
    }
    case pag::LayerType::Shape: {
      auto* legacy = static_cast<pag::ShapeLayer*>(legacyLayer);
      auto* layer = state->document->makeNode<Layer>(LegacyLayerTargetId(legacyLayer));
      layer->name = legacyLayer->name;
      layer->visible = legacyLayer->isActive;
      layer->blendMode = ConvertBlendMode(legacyLayer->blendMode);
      ConvertTransform2D(state, legacyLayer->transform, layer, legacyLayer->startTime);
      ConvertShapeElementList(state, legacy->contents, &layer->contents, legacyLayer->startTime,
                              false);
      InsertLegacyGeometryMerge(state, &layer->contents, layer->id);
      ConvertLayerMasks(state, legacyLayer, layer);
      ConvertLayerEffects(state, legacyLayer, layer);
      ConvertLayerStyles(state, legacyLayer, layer);
      return layer;
    }
    case pag::LayerType::Text: {
      // Text layers migrate as a TextBox with a runtime-shaped Text element (spec 7.2): the
      // document's text string and font properties carry over; glyph-exact migration lands with
      // the legacy glyph exporter. The text channel of the Text node is the editable target.
      auto* legacyText = static_cast<pag::TextLayer*>(legacyLayer);
      auto* layer = state->document->makeNode<Layer>(LegacyLayerTargetId(legacyLayer));
      layer->name = legacyLayer->name;
      layer->visible = legacyLayer->isActive;
      layer->blendMode = ConvertBlendMode(legacyLayer->blendMode);
      ConvertTransform2D(state, legacyLayer->transform, layer, legacyLayer->startTime);
      auto textDocument = legacyText->getTextDocument();
      if (textDocument != nullptr) {
        auto sourceTextAnimated =
            legacyText->sourceText != nullptr && legacyText->sourceText->animatable();
        auto* textBox = state->document->makeNode<TextBox>(
            sourceTextAnimated ? LegacyLayerTargetId(legacyLayer) + "-textbox" : "");
        textBox->position.x = textDocument->boxTextPos.x;
        textBox->position.y = textDocument->boxTextPos.y;
        // The legacy renderer never compresses CJK punctuation and always lays glyphs out in
        // logical order, so point text needs the legacy typesetting mode too; the box-only
        // behaviors (fixed pitch, shrink-to-fit, greedy breaking, slot centering) kick in when a
        // box size is present.
        textBox->typesetting = Typesetting::Legacy;
        if (textDocument->boxText) {
          textBox->width = textDocument->boxTextSize.x;
          textBox->height = textDocument->boxTextSize.y;
        }
        auto* text = state->document->makeNode<Text>("pag-editable-text-" +
                                                     std::to_string(state->textIdCounter++));
        text->text = textDocument->text;
        text->fontFamily = textDocument->fontFamily;
        text->fontStyle = textDocument->fontStyle;
        text->fontSize = textDocument->fontSize;
        text->fauxBold = textDocument->fauxBold;
        text->fauxItalic = textDocument->fauxItalic;
        // Legacy tracking is 1/1000 em, the same convention as the PAGX Text field.
        text->tracking = textDocument->tracking;
        if (!textDocument->boxText) {
          // Legacy point text anchors the first line's baseline at the layer origin; combined
          // with the box's NaN width, Center/End become the legacy centered/right drawX offsets.
          text->baseline = TextBaseline::Alphabetic;
        }
        // The legacy baselineShift lifts every line's baseline (drawY = baseline - shift) and the
        // box-text firstBaseLine anchors the first baseline relative to the layer origin. Vertical
        // text lays out in a frame rotated by 90 degrees whose box top is the box's right edge
        // (TextRenderer CreateTextLayout: layout firstBaseLine = boxRight - firstBaseLine), so
        // the box-local distance is measured from the right edge there.
        auto isVerticalText = textDocument->direction == pag::TextDirection::Vertical;
        text->baselineShift = textDocument->baselineShift;
        if (textDocument->boxText && textDocument->firstBaseLine != 0) {
          if (isVerticalText) {
            text->firstBaseLine = textDocument->boxTextPos.x + textDocument->boxTextSize.x -
                                  textDocument->firstBaseLine;
          } else {
            text->firstBaseLine = textDocument->firstBaseLine - textDocument->boxTextPos.y;
          }
        }
        if (textDocument->backgroundAlpha > 0) {
          text->backgroundColor = ConvertColor(textDocument->backgroundColor);
          text->backgroundAlpha = textDocument->backgroundAlpha / 255.0f;
        }
        textBox->elements.push_back(text);
        MigrateSourceTextAnimation(state, legacyText, text, textBox);
        MigrateTextAnimators(state, legacyText, textBox);
        MigrateTextPathOptions(state, legacyText, textBox);
        // The legacy derives line spacing from the document leading (auto = 1.2 x fontSize); the
        // PAGX auto mode uses font metrics instead, so the spacing is always mapped explicitly.
        textBox->lineHeight = LegacyLineHeight(textDocument.get());
        textBox->textAlign = ConvertJustification(textDocument->justification);
        if (textDocument->boxText) {
          textBox->textAlignLast = ConvertJustificationLast(textDocument->justification);
        }
        if (textDocument->direction == pag::TextDirection::Vertical) {
          textBox->writingMode = WritingMode::Vertical;
        }
        if (textDocument->justification == pag::ParagraphJustification::FullJustifyLastLineCenter ||
            textDocument->justification == pag::ParagraphJustification::FullJustifyLastLineRight ||
            textDocument->justification == pag::ParagraphJustification::FullJustifyLastLineFull) {
          state->warn(PAGExportWarning::UnsupportedColorSource,
                      "justified text last-line alignment approximated as start");
        }
        // The legacy paints StrokeAndFill text as two passes over the glyph paths: fill first,
        // then the stroke when strokeOverFill is set (the stroke covers the fill edge), or the
        // reverse otherwise. The element order encodes the same stacking (M0: earlier painters
        // render below later ones), and the legacy's CopyLines drops the stroke pass entirely
        // for a stroke-and-fill text whose width is under 0.1px.
        Element* fillElement = nullptr;
        if (textDocument->applyFill) {
          auto* fill = state->document->makeNode<Fill>();
          auto* solid = state->document->makeNode<SolidColor>();
          solid->color = ConvertColor(textDocument->fillColor);
          fill->color = solid;
          fillElement = fill;
        }
        Element* strokeElement = nullptr;
        if (textDocument->applyStroke && textDocument->strokeWidth >= 0.1f) {
          auto* stroke = state->document->makeNode<Stroke>();
          auto* solid = state->document->makeNode<SolidColor>();
          solid->color = ConvertColor(textDocument->strokeColor);
          stroke->color = solid;
          stroke->width = textDocument->strokeWidth;
          strokeElement = stroke;
        }
        if (textDocument->strokeOverFill || strokeElement == nullptr) {
          if (fillElement != nullptr) {
            textBox->elements.push_back(fillElement);
          }
          if (strokeElement != nullptr) {
            textBox->elements.push_back(strokeElement);
          }
        } else {
          textBox->elements.push_back(strokeElement);
          if (fillElement != nullptr) {
            textBox->elements.push_back(fillElement);
          }
        }
        layer->contents.push_back(textBox);
        state->convertedTexts.push_back({legacyText, text, state->currentComposition});
      }
      // The legacy renderer applies layer effects to every layer type; text layers carry them
      // the same way (the runtime applies node->filters uniformly in buildLayerInto).
      ConvertLayerEffects(state, legacyLayer, layer);
      ConvertLayerStyles(state, legacyLayer, layer);
      ConvertLayerMasks(state, legacyLayer, layer);
      return layer;
    }
    case pag::LayerType::Image: {
      auto* legacyImage = static_cast<pag::ImageLayer*>(legacyLayer);
      auto* layer = state->document->makeNode<Layer>(LegacyLayerTargetId(legacyLayer));
      layer->name = legacyLayer->name;
      layer->visible = legacyLayer->isActive;
      layer->blendMode = ConvertBlendMode(legacyLayer->blendMode);
      // The layer mirrors the image bounds so the layout system derives its size from the
      // content instead of a default box (a default-sized layer clips its pattern fill).
      auto imageBounds = legacyImage->getBounds();
      layer->width = imageBounds.right - imageBounds.left;
      layer->height = imageBounds.bottom - imageBounds.top;
      ConvertTransform2D(state, legacyLayer->transform, layer, legacyLayer->startTime);
      if (legacyImage->imageBytes != nullptr && legacyImage->imageBytes->fileBytes != nullptr) {
        auto* imageBytes = legacyImage->imageBytes;
        auto bounds = legacyImage->getBounds();
        auto* rect = state->document->makeNode<Rectangle>();
        rect->size.width = bounds.right - bounds.left;
        rect->size.height = bounds.bottom - bounds.top;
        rect->position.x = (bounds.right + bounds.left) / 2;
        rect->position.y = (bounds.bottom + bounds.top) / 2;
        layer->contents.push_back(rect);
        auto* fill = state->document->makeNode<Fill>();
        auto* pattern = state->document->makeNode<ImagePattern>(
            "pag-editable-image-" + std::to_string(state->imageIdCounter++));
        auto* image = state->document->makeNode<Image>();
        image->data =
            Data::MakeWithCopy(imageBytes->fileBytes->data(), imageBytes->fileBytes->length());
        pattern->image = image;
        // Legacy image bytes store the original image cropped to the anchor and scaled by
        // scaleFactor; the legacy renderer maps stored pixels with
        // translate(-anchor) * scale(1 / scaleFactor) (ImageContentCache.cpp). Mirror that
        // mapping on the pattern matrix and disable per-geometry fitting so the bitmap lands
        // exactly where the legacy renderer put it; the default Decal tile mode keeps the
        // stripped transparent border empty. The mapping applies even with a zero anchor and a unit
        // scale factor: a border stripped only at the right/bottom edge leaves a bitmap smaller
        // than the bounds, which the legacy draws at its native size. Files without the metadata
        // (width == 0, V1) keep stretching the bitmap over the bounds.
        if (imageBytes->width > 0 && imageBytes->height > 0) {
          auto scaleFactor = imageBytes->scaleFactor > 0.0f ? imageBytes->scaleFactor : 1.0f;
          auto defaultScaleMode = LegacyImageScaleMode(state->file, legacyImage);
          // The metadata sizes describe the logical layer, not the encoded bitmap (a square
          // asset can sit in a tall layer), so read the real bitmap dimensions from the header
          // before deciding that the authored image spans the whole rect.
          auto encoded = tgfx::Image::MakeFromEncoded(ToTGFXData(image->data));
          auto spansBounds = encoded != nullptr &&
                             pag::FloatNearlyEqual(static_cast<float>(encoded->width()),
                                                   bounds.right - bounds.left) &&
                             pag::FloatNearlyEqual(static_cast<float>(encoded->height()),
                                                   bounds.bottom - bounds.top);
          if (!image->isSequence && spansBounds && pag::FloatNearlyEqual(scaleFactor, 1.0f) &&
              imageBytes->anchorX == 0 && imageBytes->anchorY == 0 &&
              defaultScaleMode != ScaleMode::None) {
            // The authored bitmap spans the whole layer rect, so the legacy fit mode reproduces
            // the original placement exactly (the fit factor is 1) and a later ViewModel image
            // replacement refits the new image the same way PAGFile::replaceImage does. With a
            // cropped or downscaled bitmap the stored mapping above is needed instead.
            pattern->scaleMode = defaultScaleMode;
          } else {
            pattern->scaleMode = ScaleMode::None;
            pattern->matrix.a = 1.0f / scaleFactor;
            pattern->matrix.d = 1.0f / scaleFactor;
            pattern->matrix.tx = -static_cast<float>(imageBytes->anchorX) / scaleFactor;
            pattern->matrix.ty = -static_cast<float>(imageBytes->anchorY) / scaleFactor;
          }
        } else {
          pattern->scaleMode = ScaleMode::Stretch;
        }
        fill->color = pattern;
        layer->contents.push_back(fill);
        state->convertedImages.push_back({legacyImage, pattern, state->currentComposition});
      }
      ConvertLayerEffects(state, legacyLayer, layer);
      ConvertLayerStyles(state, legacyLayer, layer);
      ConvertLayerMasks(state, legacyLayer, layer);
      return layer;
    }
    default:
      state->warn(PAGExportWarning::UnsupportedColorSource,
                  "unsupported legacy layer type: " + legacyLayer->name);
      return nullptr;
  }
}

// Root animation fallback (design doc 7.3): a legacy file always has a duration, so the root
// document gets a same-length same-framerate Animation placed first, becoming the default
// timeline even when no keyframes exist.
void EnsureRootAnimation(ConvertState* state, pag::File* file) {
  auto* animation = state->document->makeNode<Animation>();
  animation->id = "pag-legacy-root";
  animation->frameRate = file->frameRate();
  // pag::File::duration() already returns FRAMES (the root composition's frame count), so the
  // duration maps directly - multiplying by the frame rate again would stretch the timeline
  // by that factor.
  animation->duration = file->duration();
  animation->loop = LoopMode::Once;
  state->document->animations.push_back(animation);
}

}  // namespace

void BuildEditableViewModel(ConvertState* state, pag::File* file, Composition* composition);

// The tgfx vector renderer wraps a RoundCorner path effect around the shape it paints, but a
// StrokeStyle strokes the shape's raw path, so a stroke ignores the corner. The legacy renderer
// rounds the path itself (in the flattened shape space, with the authored radius pre-scaled by the
// enclosing matrix), so its stroke follows the rounded outline. Bake the corner into the geometry
// whenever a following stroke consumes it and the element list is simple enough to flatten
// exactly; otherwise the RoundCorner node stays and the approximation is reported.
static bool IsPrimitiveGeometry(const Element* element) {
  if (element == nullptr) {
    return false;
  }
  switch (element->nodeType()) {
    case NodeType::Rectangle:
    case NodeType::Ellipse:
    case NodeType::Polystar:
    case NodeType::Path:
      return true;
    default:
      return false;
  }
}

static bool IsPaintElement(const Element* element) {
  return element != nullptr &&
         (element->nodeType() == NodeType::Fill || element->nodeType() == NodeType::Stroke);
}

// Matches the renderer's group matrix (BuildGroupMatrix) but reads the authored position: the
// importer runs before the document layout pass, so renderPosition() is not resolved yet.
static tgfx::Matrix BuildShapeGroupMatrix(const Group* group) {
  auto matrix = tgfx::Matrix::I();
  if (!pag::FloatNearlyZero(group->anchor.x) || !pag::FloatNearlyZero(group->anchor.y)) {
    matrix = tgfx::Matrix::MakeTrans(-group->anchor.x, -group->anchor.y);
  }
  if (!pag::FloatNearlyZero(group->scale.x - 1.0f) ||
      !pag::FloatNearlyZero(group->scale.y - 1.0f)) {
    matrix = tgfx::Matrix::MakeScale(group->scale.x, group->scale.y) * matrix;
  }
  if (!pag::FloatNearlyZero(group->skew)) {
    matrix = tgfx::Matrix::MakeRotate(group->skewAxis) * matrix;
    tgfx::Matrix shear = {};
    shear.setSkewX(std::tan(pag::DegreesToRadians(-group->skew)));
    matrix = shear * matrix;
    matrix = tgfx::Matrix::MakeRotate(-group->skewAxis) * matrix;
  }
  if (!pag::FloatNearlyZero(group->rotation)) {
    matrix = tgfx::Matrix::MakeRotate(group->rotation) * matrix;
  }
  if (!pag::FloatNearlyZero(group->position.x) || !pag::FloatNearlyZero(group->position.y)) {
    matrix = tgfx::Matrix::MakeTrans(group->position.x, group->position.y) * matrix;
  }
  return matrix;
}

// A bakeable list has only static geometry before the corner and paints after it; animated Path
// nodes are allowed because their data channel is baked key by key, while an animated radius, an
// animated non-Path primitive, or any modifier in between keeps the RoundCorner node.
static bool FindBakeableRoundCorner(const std::vector<Element*>& elements, size_t* cornerIndex) {
  size_t corner = elements.size();
  size_t geometryCount = 0;
  for (size_t i = 0; i < elements.size(); i++) {
    auto* element = elements[i];
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::RoundCorner) {
      if (corner != elements.size()) {
        return false;
      }
      corner = i;
      continue;
    }
    if (corner == elements.size()) {
      if (!IsPrimitiveGeometry(element) ||
          (!element->id.empty() && element->nodeType() != NodeType::Path)) {
        return false;
      }
      geometryCount++;
      continue;
    }
    if (!IsPaintElement(element)) {
      return false;
    }
  }
  if (corner == elements.size() || geometryCount == 0 || !elements[corner]->id.empty()) {
    return false;
  }
  for (size_t i = corner + 1; i < elements.size(); i++) {
    if (elements[i] != nullptr && elements[i]->nodeType() == NodeType::Stroke) {
      *cornerIndex = corner;
      return true;
    }
  }
  return false;
}

static bool BakePathValue(const tgfx::Path& source, const tgfx::Matrix& shapeMatrix,
                          const tgfx::Matrix& inverse, const tgfx::PathEffect& effect,
                          tgfx::Path* result) {
  auto path = source;
  path.transform(shapeMatrix);
  if (!effect.filterPath(&path)) {
    return false;
  }
  path.transform(inverse);
  *result = std::move(path);
  return true;
}

// Rewrites an animated Path's data channel (and its static fallback value) with the baked path so
// every keyframe outline carries the rounded corners in the flattened shape space.
static bool BakeAnimatedPath(ConvertState* state, Composition* composition, Path* path,
                             const tgfx::Matrix& shapeMatrix, const tgfx::Matrix& inverse,
                             const tgfx::PathEffect& effect) {
  if (composition == nullptr || path->id.empty()) {
    return false;
  }
  std::vector<TypedChannel<PathData*>*> dataChannels = {};
  for (auto* node : composition->animations) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    auto* animation = static_cast<Animation*>(node);
    for (auto* object : animation->objects) {
      if (object == nullptr || object->target != path->id) {
        continue;
      }
      for (auto* channel : object->channels) {
        if (channel == nullptr || channel->name != "data") {
          return false;
        }
        dataChannels.push_back(static_cast<TypedChannel<PathData*>*>(channel));
      }
    }
  }
  if (dataChannels.empty()) {
    return false;
  }
  ModifierResolver resolver(state->document);
  if (path->data != nullptr) {
    tgfx::Path baked = {};
    if (!BakePathValue(ToTGFX(*path->data), shapeMatrix, inverse, effect, &baked)) {
      return false;
    }
    path->data = resolver.makePathData(baked, "");
  }
  for (auto* channel : dataChannels) {
    int index = 0;
    for (auto& keyframe : channel->keyframes) {
      if (keyframe.value == nullptr) {
        continue;
      }
      tgfx::Path baked = {};
      if (!BakePathValue(ToTGFX(*keyframe.value), shapeMatrix, inverse, effect, &baked)) {
        return false;
      }
      auto id = path->id + "-baked-" + std::to_string(index++);
      keyframe.value = resolver.makePathData(baked, id);
    }
  }
  return true;
}

static bool BakeStrokeRoundCorners(ConvertState* state, Composition* composition,
                                   std::vector<Element*>* elements, const tgfx::Matrix& shapeMatrix,
                                   bool animatedTransform) {
  size_t cornerIndex = 0;
  if (animatedTransform || !FindBakeableRoundCorner(*elements, &cornerIndex)) {
    return false;
  }
  auto* corner = static_cast<RoundCorner*>((*elements)[cornerIndex]);
  auto effect = tgfx::PathEffect::MakeCorner(corner->radius * shapeMatrix.getMaxScale());
  if (effect == nullptr) {
    return false;
  }
  auto inverse = shapeMatrix;
  if (!inverse.invert(&inverse)) {
    return false;
  }
  ModifierResolver resolver(state->document);
  std::vector<Element*> baked = {};
  baked.reserve(cornerIndex);
  for (size_t i = 0; i < cornerIndex; i++) {
    auto* element = (*elements)[i];
    if (element == nullptr) {
      continue;
    }
    if (!element->id.empty()) {
      auto* path = static_cast<Path*>(element);
      if (!BakeAnimatedPath(state, composition, path, shapeMatrix, inverse, *effect)) {
        return false;
      }
      baked.push_back(path);
      continue;
    }
    auto path = ModifierResolver::BuildPrimitivePath(element);
    if (path.isEmpty()) {
      return false;
    }
    tgfx::Path rounded = {};
    if (!BakePathValue(path, shapeMatrix, inverse, *effect, &rounded)) {
      return false;
    }
    baked.push_back(resolver.makePathElement(rounded));
  }
  std::vector<Element*> result = {};
  result.reserve(elements->size() - 1);
  for (auto* element : baked) {
    result.push_back(element);
  }
  for (size_t i = cornerIndex + 1; i < elements->size(); i++) {
    result.push_back((*elements)[i]);
  }
  *elements = std::move(result);
  return true;
}

// Reports round corners that could not be baked: PAGX rounds the geometry before the group
// stretch while the legacy renderer scales the radius first, so a non-uniform matrix distorts
// them differently.
static void WarnUnbakedRoundCorners(ConvertState* state, const std::vector<Element*>& elements,
                                    const tgfx::Matrix& shapeMatrix) {
  if (!HasRoundCorner(elements)) {
    return;
  }
  auto scales = shapeMatrix.getAxisScales();
  if (pag::FloatNearlyEqual(scales.x, scales.y)) {
    return;
  }
  state->warn(PAGExportWarning::ApproximateRoundCorners,
              "round corners under a non-uniform group scale are approximated: the legacy "
              "renderer applies the radius after scaling, PAGX rounds before stretching");
}

static void CollectAnimatedTargets(const Composition* composition,
                                   std::unordered_set<std::string>* targets) {
  for (auto* node : composition->animations) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    for (auto* object : static_cast<Animation*>(node)->objects) {
      if (object != nullptr) {
        targets->insert(object->target);
      }
    }
  }
}

static void BakeStrokeRoundCornersInElements(ConvertState* state, Composition* composition,
                                             const std::unordered_set<std::string>& animatedTargets,
                                             std::vector<Element*>* elements,
                                             const tgfx::Matrix& shapeMatrix,
                                             bool animatedTransform) {
  if (BakeStrokeRoundCorners(state, composition, elements, shapeMatrix, animatedTransform)) {
    return;
  }
  WarnUnbakedRoundCorners(state, *elements, shapeMatrix);
  for (auto* element : *elements) {
    if (element == nullptr || element->nodeType() != NodeType::Group) {
      continue;
    }
    auto* group = static_cast<Group*>(element);
    bool childAnimated = animatedTransform || animatedTargets.count(group->id) != 0;
    BakeStrokeRoundCornersInElements(state, composition, animatedTargets, &group->elements,
                                     shapeMatrix * BuildShapeGroupMatrix(group), childAnimated);
  }
}

static bool HasRoundCornerWithStroke(const std::vector<Element*>& elements) {
  bool hasCorner = false;
  bool hasStroke = false;
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::RoundCorner) {
      hasCorner = true;
    } else if (element->nodeType() == NodeType::Stroke) {
      hasStroke = true;
    } else if (element->nodeType() == NodeType::Group &&
               HasRoundCornerWithStroke(static_cast<Group*>(element)->elements)) {
      return true;
    }
  }
  return hasCorner && hasStroke;
}

// The bake needs resolved layout values; skip the extra layout pass when no list mixes a round
// corner with a stroke (the common case for text/image-heavy documents).
static bool NeedsStrokeRoundCornerBaking(const Composition* composition,
                                         std::unordered_set<const Composition*>* visited) {
  if (composition == nullptr || !visited->insert(composition).second) {
    return false;
  }
  for (auto* layer : composition->layers) {
    if (layer == nullptr) {
      continue;
    }
    if (HasRoundCornerWithStroke(layer->contents)) {
      return true;
    }
    for (auto* child : layer->children) {
      if (child != nullptr && HasRoundCornerWithStroke(child->contents)) {
        return true;
      }
    }
    if (NeedsStrokeRoundCornerBaking(layer->composition, visited)) {
      return true;
    }
  }
  return false;
}

static void BakeStrokeRoundCornersInComposition(ConvertState* state, Composition* composition,
                                                std::unordered_set<Composition*>* visited) {
  if (composition == nullptr || !visited->insert(composition).second) {
    return;
  }
  std::unordered_set<std::string> animatedTargets = {};
  CollectAnimatedTargets(composition, &animatedTargets);
  for (auto* layer : composition->layers) {
    if (layer == nullptr) {
      continue;
    }
    BakeStrokeRoundCornersInElements(state, composition, animatedTargets, &layer->contents,
                                     tgfx::Matrix::I(), false);
    for (auto* child : layer->children) {
      if (child != nullptr) {
        BakeStrokeRoundCornersInElements(state, composition, animatedTargets, &child->contents,
                                         tgfx::Matrix::I(), false);
      }
    }
    if (layer->composition != nullptr) {
      BakeStrokeRoundCornersInComposition(state, layer->composition, visited);
    }
  }
}

std::shared_ptr<PAGXDocument> LegacyPAGImporter::Convert(const std::shared_ptr<pag::File>& file,
                                                         std::vector<PAGExportIssue>* issues) {
  if (file == nullptr) {
    return nullptr;
  }
  auto document = PAGXDocument::Make(file->width(), file->height());
  ConvertState state = {};
  state.document = document.get();
  state.file = file.get();
  state.issues = issues;

  auto* rootLayer = file->getRootLayer();
  if (rootLayer == nullptr || rootLayer->composition == nullptr) {
    return nullptr;
  }
  Composition* composition = nullptr;
  if (rootLayer->composition->type() == pag::CompositionType::Vector) {
    composition = ConvertComposition(
        &state, static_cast<pag::VectorComposition*>(rootLayer->composition), file->frameRate());
  } else if (rootLayer->composition->type() == pag::CompositionType::Video ||
             rootLayer->composition->type() == pag::CompositionType::Bitmap) {
    composition = ConvertSequenceComposition(&state, rootLayer->composition);
  }
  if (composition == nullptr) {
    return nullptr;
  }
  // The converted tree hangs off a single root layer that references the composition.
  auto* topLayer = document->makeNode<Layer>();
  topLayer->composition = composition;
  // The slot layer mirrors the composition size so the layout system derives its bounds from
  // the content instead of a default 4x4 box (a clipped slot would cut the content).
  topLayer->width = composition->width;
  topLayer->height = composition->height;
  // The legacy root composition clips its content to its own size like any vector precompose.
  topLayer->clipToBounds = rootLayer->composition->type() == pag::CompositionType::Vector;
  document->layers.push_back(topLayer);

  // The root fallback animation always exists (design doc 7.3): legacy files have a single
  // time axis, so the document gets a same-length same-framerate root Animation placed first,
  // becoming the default timeline. Migrated composition-scoped animations auto-play on top of
  // it, and time-locked children read this timeline as the parent clock.
  EnsureRootAnimation(&state, file.get());

  // Stroke-and-round-corner groups are baked before the document is handed out (see
  // BakeStrokeRoundCornersInComposition), so the migrated stroke follows the rounded path like
  // the legacy renderer. The bake reads resolved render positions and sizes, so run the layout
  // pass first (the scene re-runs it after load; applyLayout is idempotent).
  std::unordered_set<const Composition*> scannedCompositions = {};
  if (NeedsStrokeRoundCornerBaking(composition, &scannedCompositions)) {
    document->applyLayout();
    std::unordered_set<Composition*> bakedCompositions = {};
    BakeStrokeRoundCornersInComposition(&state, composition, &bakedCompositions);
  }

  // Editable mapping (spec 7.2): the legacy editable index lists resolve onto the converted
  // nodes; each entry becomes a ViewModel property (text<i> / image<i>) bound to the migrated
  // node's channel. A null list means every layer of that type is editable.
  BuildEditableViewModel(&state, file.get(), composition);
  return document;
}

// Builds the editable ViewModel (spec 7.2). Both legacy APIs address their target by the index
// in File::numTexts / File::numImages order (PAGFile::replaceText/replaceImage resolve that
// index directly), so each ViewModel property keeps the same number: text<i> edits the layer
// replaceText(i) edits, image<i> the image group replaceImage(i) edits. The schema attaches at
// the document level (every nested data context reaches $vm.* through its parent chain), while
// each DataBind attaches to the composition owning its target so the runtime scope check
// resolves inside the same binding.
void BuildEditableViewModel(ConvertState* state, pag::File* file, Composition* composition) {
  if (composition == nullptr) {
    return;
  }
  auto* viewModel = state->document->makeNode<ViewModel>("pag-editable-vm");
  std::unordered_map<Composition*, std::vector<DataBind*>> bindsByComposition = {};

  std::vector<std::pair<int, ConvertState::ConvertedTextEntry>> editableTexts = {};
  if (file->editableTexts != nullptr) {
    for (auto index : *file->editableTexts) {
      auto* legacyText = file->getTextAt(index);
      if (legacyText == nullptr) {
        continue;
      }
      for (auto& entry : state->convertedTexts) {
        if (entry.legacy == legacyText) {
          editableTexts.emplace_back(index, entry);
          break;
        }
      }
    }
  } else {
    for (int index = 0; index < file->numTexts(); index++) {
      auto* legacyText = file->getTextAt(index);
      if (legacyText == nullptr) {
        continue;
      }
      for (auto& entry : state->convertedTexts) {
        if (entry.legacy == legacyText) {
          editableTexts.emplace_back(index, entry);
          break;
        }
      }
    }
  }
  for (auto& slot : editableTexts) {
    auto* property = state->document->makeNode<ViewModelProperty>();
    property->name = "text" + std::to_string(slot.first);
    property->propertyType = ViewModelPropertyType::String;
    property->defaultString = slot.second.node->text;
    viewModel->properties.push_back(property);
    auto* bind = state->document->makeNode<DataBind>();
    bind->source = "$vm." + property->name;
    bind->target = "@" + slot.second.node->id;
    bind->channel = "text";
    bindsByComposition[slot.second.composition].push_back(bind);
  }

  std::vector<std::pair<int, std::vector<ConvertState::ConvertedImageEntry>>> editableImages = {};
  for (int group = 0; group < file->numImages(); group++) {
    if (file->editableImages != nullptr &&
        std::find(file->editableImages->begin(), file->editableImages->end(), group) ==
            file->editableImages->end()) {
      continue;
    }
    std::vector<ConvertState::ConvertedImageEntry> entries = {};
    for (auto* legacyImage : file->getImageAt(group)) {
      for (auto& entry : state->convertedImages) {
        if (entry.legacy == legacyImage) {
          entries.push_back(entry);
          break;
        }
      }
    }
    if (!entries.empty()) {
      editableImages.emplace_back(group, std::move(entries));
    }
  }
  for (auto& slot : editableImages) {
    auto* property = state->document->makeNode<ViewModelProperty>();
    property->name = "image" + std::to_string(slot.first);
    property->propertyType = ViewModelPropertyType::Image;
    property->defaultImage = slot.second.front().node->image;
    viewModel->properties.push_back(property);
    for (auto& entry : slot.second) {
      auto* bind = state->document->makeNode<DataBind>();
      bind->source = "$vm." + property->name;
      bind->target = "@" + entry.node->id;
      bind->channel = "image";
      bindsByComposition[entry.composition].push_back(bind);
    }
  }

  if (viewModel->properties.empty()) {
    return;
  }
  state->document->viewModel = viewModel;
  for (auto& pair : bindsByComposition) {
    if (pair.first == nullptr) {
      continue;
    }
    for (auto* bind : pair.second) {
      pair.first->dataBinds.push_back(bind);
    }
  }
}

}  // namespace pagx
