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

#include "pagx/html/animation/HTMLAnimationMixedLayout.h"
#include <cmath>
#include <iomanip>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include "pagx/LayoutContext.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationGlyphCss.h"
#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/UTF8Utils.h"
#include "tgfx/core/Font.h"

namespace pagx {
namespace html_animation {

namespace {

// Ceilings for the budgets that guard the expensive paths: a channel longer than this is not treated
// as a hand-authored curve, and a mixed text pose beyond these bounds is refused with an error rather
// than ground through per glyph.
constexpr size_t MAX_KEYS_PER_CHANNEL = 4096;
constexpr int MAX_MIXED_GLYPHS = 1024;
constexpr Frame MAX_MIXED_DURATION_FRAMES = 4096;
constexpr double MAX_MIXED_GLYPH_FRAMES = 262144.0;

template <typename T>
bool MixedKeysOrdered(const Channel* channel) {
  const auto& keys = static_cast<const TypedChannel<T>*>(channel)->keyframes;
  if (keys.empty() || keys.size() > MAX_KEYS_PER_CHANNEL) {
    return false;
  }
  for (size_t index = 1; index < keys.size(); ++index) {
    if (keys[index].time <= keys[index - 1].time) {
      return false;
    }
  }
  return true;
}

}  // namespace

bool MixedObjectSupported(const AnimationObject* object, const Node* target) {
  for (const auto* channel : object->channels) {
    if (channel == nullptr) {
      continue;
    }
    if (LookupChannelRole(target->nodeType(), channel->name) == TargetChannelRole::Unknown) {
      return false;
    }
    bool color = channel->name == "fillColor" || channel->name == "strokeColor";
    if (color) {
      if (channel->valueType() != ChannelValueType::Color || !MixedKeysOrdered<Color>(channel)) {
        return false;
      }
    } else if (channel->valueType() != ChannelValueType::Float ||
               !MixedKeysOrdered<float>(channel)) {
      return false;
    }
  }
  return true;
}

namespace {

// Only a hold segment changes its value at a key. Keep continuous channels evaluated at that key
// while replacing hold channels by their left-hand value in this temporary, export-local snapshot.
template <typename T>
void MixedHoldLeft(const Channel*& channel, Frame time,
                   std::vector<std::unique_ptr<Channel>>& storage) {
  if (channel == nullptr) {
    return;
  }
  const auto& keys = static_cast<const TypedChannel<T>*>(channel)->keyframes;
  size_t index = 0;
  while (index < keys.size() && keys[index].time < time) {
    ++index;
  }
  if (index == 0 || index == keys.size() || keys[index].time != time ||
      !IsHoldInterpolation(keys[index - 1].interpolation)) {
    return;
  }
  auto constant = std::make_unique<TypedChannel<T>>();
  constant->keyframes.push_back(keys[index - 1]);
  channel = constant.get();
  storage.push_back(std::move(constant));
}

BundleChannelSet MixedLeftState(const BundleChannelSet& channels, Frame time,
                                std::vector<std::unique_ptr<Channel>>& storage) {
  auto state = channels;
  const Channel** floats[] = {
      &state.fontSizeCh,    &state.letterSpacingCh, &state.rangeStartCh,     &state.rangeEndCh,
      &state.rangeOffsetCh, &state.rangeEaseInCh,   &state.rangeEaseOutCh,   &state.rangeWeightCh,
      &state.modPosXCh,     &state.modPosYCh,       &state.modRotationCh,    &state.modScaleXCh,
      &state.modScaleYCh,   &state.modSkewCh,       &state.modSkewAxisCh,    &state.modAnchorXCh,
      &state.modAnchorYCh,  &state.modAlphaCh,      &state.modStrokeWidthCh, &state.textAnchorXCh,
      &state.textAnchorYCh};
  for (auto slot : floats) {
    MixedHoldLeft<float>(*slot, time, storage);
  }
  MixedHoldLeft<Color>(state.modFillColorCh, time, storage);
  MixedHoldLeft<Color>(state.modStrokeColorCh, time, storage);
  return state;
}

}  // namespace

namespace {

bool ValidateLayoutRequest(const RangeSelectorGlyph& glyph, const BundleChannelSet& channels,
                           const BundleTimingInfo& timing, std::string& error) {
  if (glyph.totalGlyphs > MAX_MIXED_GLYPHS ||
      timing.effectiveDuration > MAX_MIXED_DURATION_FRAMES ||
      static_cast<double>(glyph.totalGlyphs) * (timing.effectiveDuration + 1) >
          MAX_MIXED_GLYPH_FRAMES) {
    error = "Mixed text animation exceeds the glyph/frame budget";
    return false;
  }
  if (channels.fontFamilyCh != nullptr || channels.fontStyleCh != nullptr ||
      channels.fauxBoldCh != nullptr || channels.fauxItalicCh != nullptr) {
    error = "Mixed text animation requires a stable font face and synthesis";
    return false;
  }
  return true;
}

// The layout owner is the Text the glyphs belong to. Only a bound font-size or letter-spacing
// channel needs it: a pose that only translates reuses the positions the writer recorded.
bool ResolveLayoutOwner(PAGXDocument& doc, const RangeSelectorGlyph& glyph,
                        const BundleChannelSet& channels, Text** out, std::string& error) {
  *out = nullptr;
  if (channels.fontSizeCh == nullptr && channels.letterSpacingCh == nullptr) {
    return true;
  }
  auto* node = ResolveTargetNode(doc, glyph.ownerText->id);
  if (node == nullptr || node != glyph.ownerText || node->nodeType() != NodeType::Text) {
    error = "Mixed text animation cannot resolve its layout owner";
    return false;
  }
  *out = static_cast<Text*>(node);
  return true;
}

// Every frame that can start a layout: each key of the window, plus the left limit of every hold.
std::set<std::pair<Frame, bool>> CollectLayoutSides(const BundleChannelSet& channels,
                                                    const BundleTimingInfo& timing) {
  std::set<Frame> times = channels.keyTimes;
  const Frame first = timing.bundleShiftFrames;
  const Frame last = first + timing.effectiveDuration;
  for (Frame frame = first; frame <= last; ++frame) {
    times.insert(frame);
  }
  std::set<std::pair<Frame, bool>> sides;
  for (Frame time : times) {
    if (time < first || time > last) {
      continue;
    }
    if (time > first && channels.holdEnds.count(time) > 0) {
      sides.insert({time, false});
    }
    sides.insert({time, true});
  }
  if (channels.pausedFrame >= 0) {
    // A paused mount holds one layout: the font size, the letter spacing, every glyph position and
    // the anchor come from that frame, so a capture that drives the timeline cannot reflow the text.
    sides.clear();
    sides.insert({channels.pausedFrame, true});
  }
  return sides;
}

bool ReadGlyphPositions(const HTMLWriterContext& ctx, const Text* owner, size_t totalGlyphs,
                        std::vector<tgfx::Point>& out, std::string& error) {
  auto found = ctx.animation.mixedTextPositions.find(owner);
  if (found == ctx.animation.mixedTextPositions.end() || found->second.size() != totalGlyphs) {
    error = "Mixed text animation has no recorded glyph positions";
    return false;
  }
  for (const auto& position : found->second) {
    out.push_back({position.x, position.y});
  }
  return true;
}

// Walks the laid-out runs and checks that the glyph mapping still matches the authored text. A
// changed mapping would attach the recorded positions to the wrong characters.
bool ValidateGlyphIdentity(const std::vector<TextLayoutGlyphRun>& runs, const Text* owner,
                           size_t totalGlyphs, std::vector<tgfx::GlyphID>& identity,
                           std::vector<tgfx::Point>& positions, std::string& error) {
  std::vector<tgfx::GlyphID> current;
  const char* cursor = owner->text.c_str();
  size_t bytesLeft = owner->text.size();
  for (const auto& run : runs) {
    if (!run.xforms.empty() || run.positions.size() != run.glyphs.size()) {
      error = "Mixed text animation does not support transformed glyph runs";
      return false;
    }
    for (size_t index = 0; index < run.glyphs.size(); ++index) {
      int32_t codepoint = 0;
      size_t length = DecodeUTF8(cursor, bytesLeft, &codepoint);
      if (length == 0 || run.glyphs[index] == 0 ||
          run.font.getGlyphID(std::string(cursor, length)) != run.glyphs[index]) {
        error = "Mixed text animation requires one stable glyph per character";
        return false;
      }
      cursor += length;
      bytesLeft -= length;
      current.push_back(run.glyphs[index]);
      positions.push_back(run.positions[index]);
    }
  }
  if (bytesLeft != 0 || current.size() != totalGlyphs ||
      (!identity.empty() && identity != current)) {
    error = "Mixed text animation changed its glyph mapping";
    return false;
  }
  identity = std::move(current);
  return true;
}

// One sampled layout: either the recorded positions of a translating pose, or a fresh layout with
// this frame's font size and letter spacing.
bool LayoutOneFrame(const HTMLWriterContext& ctx, LayoutContext& context,
                    const BundleChannelSet& channels, const std::pair<Frame, bool>& side,
                    const Text* owner, Text* text, const RangeSelectorGlyph& glyph,
                    MixedLayoutCache& cache, std::vector<tgfx::GlyphID>& identity,
                    std::string& error) {
  Frame frame = side.first;
  std::vector<std::unique_ptr<Channel>> storage;
  auto state = side.second ? channels : MixedLeftState(channels, frame, storage);
  MixedLayoutFrame sample;
  sample.time = frame;
  sample.leftLimit = !side.second;
  sample.fontSize = owner->renderFontSize();
  if (text == nullptr) {
    if (!ReadGlyphPositions(ctx, owner, static_cast<size_t>(glyph.totalGlyphs), sample.positions,
                            error)) {
      return false;
    }
    cache.frames.push_back(std::move(sample));
    return true;
  }
  auto params = MakeGlyphParams(text);
  params.fontSize = EvalFloatChannel(state.fontSizeCh, frame, params.fontSize, state.frameRate);
  params.letterSpacing =
      EvalFloatChannel(state.letterSpacingCh, frame, params.letterSpacing, state.frameRate);
  if (!std::isfinite(params.fontSize) || params.fontSize <= 0.0f ||
      !std::isfinite(params.letterSpacing)) {
    error = "Mixed text animation has invalid layout parameters";
    return false;
  }
  auto layout = MakeStandaloneParams(text);
  TextLayoutResult result = TextLayout::Layout({{text, params}}, layout, &context);
  const std::vector<TextLayoutGlyphRun>* runs = result.getGlyphRuns(text);
  sample.fontSize = params.fontSize * layout.textScale;
  if (runs == nullptr || runs->empty()) {
    error = "Mixed text animation produced no glyph layout";
    return false;
  }
  if (!ValidateGlyphIdentity(*runs, owner, static_cast<size_t>(glyph.totalGlyphs), identity,
                             sample.positions, error)) {
    return false;
  }
  cache.frames.push_back(std::move(sample));
  return true;
}

}  // namespace

bool BuildMixedLayoutFrames(PAGXDocument& doc, const BundleChannelSet& channels,
                            const BundleTimingInfo& timing, MixedLayoutCache& cache,
                            const HTMLWriterContext& ctx, std::string& error) {
  const auto& glyph = *channels.rangeGlyph;
  const auto* owner = glyph.ownerText;
  Text* text = nullptr;
  if (!ResolveLayoutOwner(doc, glyph, channels, &text, error)) {
    return false;
  }
  // The budget and font-face limits guard the per-frame layout pass. A pose that only translates
  // reuses the positions the writer recorded, so it costs nothing and must not inherit the limits
  // of the layout channel another animation was going to drive.
  if (text != nullptr && !ValidateLayoutRequest(glyph, channels, timing, error)) {
    return false;
  }
  cache.fontSizeChannel = channels.fontSizeCh;
  cache.spacingChannel = channels.letterSpacingCh;
  const auto sides = CollectLayoutSides(channels, timing);
  LayoutContext context(&doc.fontConfig());
  std::vector<tgfx::GlyphID> identity;
  for (const auto& side : sides) {
    if (!LayoutOneFrame(ctx, context, channels, side, owner, text, glyph, cache, identity, error)) {
      return false;
    }
  }
  return true;
}

std::string MixedGlyphStops(const BundleChannelSet& channels, const BundleTimingInfo& timing,
                            const MixedLayoutCache& layout) {
  const auto& glyph = *channels.rangeGlyph;
  std::string stops;
  const bool paused = channels.pausedFrame >= 0;
  for (const auto& sample : layout.frames) {
    // A paused mount's single layout is evaluated at the paused frame; its stops below repeat that
    // one state across the window instead of following the output time.
    const Frame sampleTime = paused ? channels.pausedFrame : sample.time;
    std::vector<std::unique_ptr<Channel>> storage;
    auto state = sample.leftLimit ? MixedLeftState(channels, sampleTime, storage) : channels;
    std::string decls = ModifierGlyphDecls(glyph, state, sampleTime);
    AppendCssDecl(decls, "font-size", CssFloatToString(sample.fontSize) + "px");
    const auto position = sample.positions[glyph.glyphIndex];
    float originX = EvalFloatChannel(state.textAnchorXCh, sampleTime, glyph.ownerText->position.x,
                                     state.frameRate) -
                    glyph.ownerText->position.x;
    float originY = EvalFloatChannel(state.textAnchorYCh, sampleTime, glyph.ownerText->position.y,
                                     state.frameRate) -
                    glyph.ownerText->position.y;
    AppendCssDecl(decls, "left", CssFloatToString(position.x + originX) + "px");
    AppendCssDecl(decls, "top",
                  CssFloatToString(position.y - sample.positions.front().y + originY) + "px");
    if (paused) {
      // Two stops on the held frame keep every visible property constant for the rest of the
      // window; the timeline no longer has a second layout to move to.
      for (Frame held : {channels.pausedFrame, channels.pausedFrame + 1}) {
        stops += "  " + FormatPercent(held - timing.bundleShiftFrames, timing.effectiveDuration) +
                 " { " + decls + "; }\n";
      }
      continue;
    }
    auto percent = FormatPercent(sample.time - timing.bundleShiftFrames, timing.effectiveDuration);
    if (sample.leftLimit) {
      std::ostringstream boundary;
      boundary << std::fixed << std::setprecision(8)
               << 100.0 * (sample.time - timing.bundleShiftFrames) / timing.effectiveDuration -
                      0.000001;
      percent = boundary.str() + "%";
    }
    stops += "  " + percent + " { " + decls + "; }\n";
  }
  return stops;
}

}  // namespace html_animation
}  // namespace pagx
