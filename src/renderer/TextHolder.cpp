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

#include "renderer/TextHolder.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <variant>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/runtime/MixUtils.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/Shape.h"
#include "tgfx/layers/vectors/ShapePath.h"

namespace pagx {

namespace {

void MixBytes(uint64_t* hash, const void* data, size_t bytes) {
  constexpr uint64_t FNV_PRIME = 0x100000001b3ULL;
  const auto* bytesData = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < bytes; ++i) {
    *hash ^= bytesData[i];
    *hash *= FNV_PRIME;
  }
}

template <typename T>
void MixValue(uint64_t* hash, const T& value) {
  MixBytes(hash, &value, sizeof(value));
}

void MixString(uint64_t* hash, const std::string& value) {
  size_t size = value.size();
  MixValue(hash, size);
  if (size > 0) {
    MixBytes(hash, value.data(), size);
  }
}

void MixMatrix(uint64_t* hash, const tgfx::Matrix& matrix) {
  float values[6] = {};
  matrix.get6(values);
  MixBytes(hash, values, sizeof(values));
}

void MixGlyphParams(uint64_t* hash, const TextGlyphParams& glyph) {
  MixString(hash, glyph.text);
  MixString(hash, glyph.fontFamily);
  MixString(hash, glyph.fontStyle);
  MixValue(hash, glyph.fontSize);
  MixValue(hash, glyph.letterSpacing);
  MixValue(hash, glyph.fauxBold);
  MixValue(hash, glyph.fauxItalic);
}

uint64_t LayoutRunsSignature(const TextGlyphParams& glyph, const tgfx::Matrix& inverse,
                             const std::vector<TextLayoutGlyphRun>& runs) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  MixGlyphParams(&hash, glyph);
  MixMatrix(&hash, inverse);
  size_t runCount = runs.size();
  MixValue(&hash, runCount);
  for (const auto& run : runs) {
    auto typeface = run.font.getTypeface();
    const void* typefacePtr = typeface.get();
    MixValue(&hash, typefacePtr);
    float size = run.font.getSize();
    MixValue(&hash, size);
    bool fauxBold = run.font.isFauxBold();
    bool fauxItalic = run.font.isFauxItalic();
    MixValue(&hash, fauxBold);
    MixValue(&hash, fauxItalic);
    size_t glyphCount = run.glyphs.size();
    MixValue(&hash, glyphCount);
    if (glyphCount > 0) {
      MixBytes(&hash, run.glyphs.data(), glyphCount * sizeof(run.glyphs[0]));
    }
    MixString(&hash, run.clusterText);
    size_t offsetCount = run.clusterOffsets.size();
    MixValue(&hash, offsetCount);
    if (offsetCount > 0) {
      MixBytes(&hash, run.clusterOffsets.data(), offsetCount * sizeof(run.clusterOffsets[0]));
    }
    size_t positionCount = run.positions.size();
    MixValue(&hash, positionCount);
    if (positionCount > 0) {
      MixBytes(&hash, run.positions.data(), positionCount * sizeof(run.positions[0]));
    }
    size_t xformCount = run.xforms.size();
    MixValue(&hash, xformCount);
    for (const auto& xform : run.xforms) {
      MixValue(&hash, xform.scos);
      MixValue(&hash, xform.ssin);
      MixValue(&hash, xform.tx);
      MixValue(&hash, xform.ty);
    }
  }
  return hash;
}

uint64_t EmbeddedSignature(const std::string& text, const tgfx::Matrix& inverse) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  MixString(&hash, text);
  MixMatrix(&hash, inverse);
  return hash;
}

void AttachCreatedText(const TextHolderEntry& entry, const std::shared_ptr<tgfx::Text>& created) {
  if (entry.placeholder != nullptr && entry.parentGroup != nullptr) {
    auto elements = entry.parentGroup->elements();
    for (auto& element : elements) {
      if (element.get() == entry.placeholder.get()) {
        element = created;
        entry.parentGroup->setElements(std::move(elements));
        return;
      }
    }
  }
  if (entry.placeholder != nullptr && entry.parentLayer != nullptr) {
    auto contents = entry.parentLayer->contents();
    for (auto& content : contents) {
      if (content.get() == entry.placeholder.get()) {
        content = created;
        entry.parentLayer->setContents(std::move(contents));
        return;
      }
    }
  }
  if (entry.parentGroup != nullptr) {
    auto elements = entry.parentGroup->elements();
    elements.push_back(created);
    entry.parentGroup->setElements(std::move(elements));
  } else if (entry.parentLayer != nullptr) {
    auto contents = entry.parentLayer->contents();
    contents.push_back(created);
    entry.parentLayer->setContents(std::move(contents));
  }
}

}  // namespace

void TextHolder::addEntry(Text* node, RuntimeTarget* target, const TextGlyphParams& glyph,
                          std::shared_ptr<tgfx::VectorGroup> parentGroup,
                          std::shared_ptr<tgfx::VectorLayer> parentLayer,
                          std::shared_ptr<tgfx::VectorElement> placeholder,
                          std::shared_ptr<tgfx::ShapePath> shapePath) {
  if (node == nullptr || target == nullptr) {
    return;
  }
  TextHolderEntry entry = {};
  entry.node = node;
  entry.target = target;
  entry.glyph = glyph;
  entry.parentGroup = std::move(parentGroup);
  entry.parentLayer = std::move(parentLayer);
  entry.placeholder = std::move(placeholder);
  entry.shapePath = std::move(shapePath);
  if (target->rawObject() == nullptr) {
    if (glyph.text.empty()) {
      entry.blobState = TextBlobState::Empty;
      entry.blobSignature = 0;
      entry.hasBlobState = true;
    }
  } else if (!node->glyphRuns.empty() && !glyph.text.empty() && glyph.text == node->text) {
    entry.blobState = TextBlobState::Embedded;
    entry.blobSignature = EmbeddedSignature(glyph.text, tgfx::Matrix::I());
    entry.hasBlobState = true;
  }
  entries.push_back(std::move(entry));
}

TextHolderEntry* TextHolder::findEntry(Text* node) {
  for (auto& entry : entries) {
    if (entry.node == node) {
      return &entry;
    }
  }
  return nullptr;
}

const TextHolderEntry* TextHolder::findEntry(const Text* node) const {
  for (const auto& entry : entries) {
    if (static_cast<const Text*>(entry.node) == node) {
      return &entry;
    }
  }
  return nullptr;
}

bool TextHolder::getGlyph(const Text* node, TextGlyphParams* out) const {
  if (out == nullptr) {
    return false;
  }
  const auto* entry = findEntry(node);
  if (entry == nullptr) {
    return false;
  }
  *out = entry->glyph;
  return true;
}

bool TextHolder::apply(Text* node, const std::string& channel, const KeyValue& value, float mix) {
  auto* entry = findEntry(node);
  if (entry == nullptr) {
    return false;
  }
  auto& glyph = entry->glyph;
  // Continuous attributes mix from the current value (the role a tgfx object plays for other
  // channels); discrete attributes ignore mix and overwrite, matching the existing writer
  // convention (WriteLayerBlendMode / WriteLayerName). Only mark dirty when the value actually
  // changes: Hold-interpolated animation channels re-apply the same value every advance, so a
  // blind dirty flag would trigger a full reshape at every draw.
  if (channel == "fontSize") {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return false;
    }
    auto mixed = MixFloat(glyph.fontSize, *v, mix);
    if (mixed == glyph.fontSize) {
      return false;
    }
    glyph.fontSize = mixed;
  } else if (channel == "letterSpacing") {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr) {
      return false;
    }
    auto mixed = MixFloat(glyph.letterSpacing, *v, mix);
    if (mixed == glyph.letterSpacing) {
      return false;
    }
    glyph.letterSpacing = mixed;
  } else if (channel == "text") {
    const auto* v = std::get_if<std::string>(&value);
    if (v == nullptr || *v == glyph.text) {
      return false;
    }
    glyph.text = *v;
  } else if (channel == "fontFamily") {
    const auto* v = std::get_if<std::string>(&value);
    if (v == nullptr || *v == glyph.fontFamily) {
      return false;
    }
    glyph.fontFamily = *v;
  } else if (channel == "fontStyle") {
    const auto* v = std::get_if<std::string>(&value);
    if (v == nullptr || *v == glyph.fontStyle) {
      return false;
    }
    glyph.fontStyle = *v;
  } else if (channel == "fauxBold") {
    const auto* v = std::get_if<bool>(&value);
    if (v == nullptr || *v == glyph.fauxBold) {
      return false;
    }
    glyph.fauxBold = *v;
  } else if (channel == "fauxItalic") {
    const auto* v = std::get_if<bool>(&value);
    if (v == nullptr || *v == glyph.fauxItalic) {
      return false;
    }
    glyph.fauxItalic = *v;
  } else {
    return false;
  }
  dirty = true;
  return true;
}

void TextHolder::applyPendingPosition(Text* node, const std::string& channel, const KeyValue& value,
                                      float mix) {
  auto* entry = findEntry(node);
  if (entry == nullptr) {
    return;
  }
  const auto* v = std::get_if<float>(&value);
  if (v == nullptr || !std::isfinite(*v)) {
    return;
  }
  if (channel == "x") {
    entry->pendingX = MixFloat(entry->hasPendingX ? entry->pendingX : 0.0f, *v, mix);
    entry->hasPendingX = true;
  } else if (channel == "y") {
    entry->pendingY = MixFloat(entry->hasPendingY ? entry->pendingY : 0.0f, *v, mix);
    entry->hasPendingY = true;
  }
}

void TextHolder::clearPendingPosition(Text* node, const std::string& channel) {
  auto* entry = findEntry(node);
  if (entry == nullptr) {
    return;
  }
  if (channel == "x") {
    entry->hasPendingX = false;
    entry->pendingX = 0.0f;
  } else if (channel == "y") {
    entry->hasPendingY = false;
    entry->pendingY = 0.0f;
  }
}

bool TextHolder::read(Text* node, const std::string& channel, KeyValue* out) const {
  if (out == nullptr) {
    return false;
  }
  const auto* entry = findEntry(node);
  if (entry == nullptr) {
    return false;
  }
  const auto& glyph = entry->glyph;
  if (channel == "text") {
    *out = KeyValue{glyph.text};
  } else if (channel == "fontFamily") {
    *out = KeyValue{glyph.fontFamily};
  } else if (channel == "fontStyle") {
    *out = KeyValue{glyph.fontStyle};
  } else if (channel == "fontSize") {
    *out = KeyValue{glyph.fontSize};
  } else if (channel == "letterSpacing") {
    *out = KeyValue{glyph.letterSpacing};
  } else if (channel == "fauxBold") {
    *out = KeyValue{glyph.fauxBold};
  } else if (channel == "fauxItalic") {
    *out = KeyValue{glyph.fauxItalic};
  } else {
    return false;
  }
  return true;
}

TextLayoutParams TextHolder::currentParams() const {
  if (box != nullptr) {
    return MakeTextBoxParams(box);
  }
  return !entries.empty() ? MakeStandaloneParams(entries.front().node) : params;
}

void TextHolder::flush(FontConfig* fontConfig, const LayoutContext* context) {
  if (context == nullptr && !dirty) {
    return;
  }
  dirty = false;
  if (entries.empty()) {
    return;
  }
  std::vector<std::vector<TextLayoutGlyphRun>> entryRuns(entries.size());
  std::vector<tgfx::Matrix> entryInverses(entries.size());
  if (context != nullptr) {
    // Consume the runs and inverse matrices produced by the current layout solve directly, so a
    // size-driven reflow never reshapes against the initial build-time box width or group matrix.
    for (size_t i = 0; i < entries.size(); ++i) {
      const auto* result = context->readTextResult(entries[i].node);
      if (result != nullptr) {
        entryRuns[i] = result->layoutRuns;
        entryInverses[i] = result->inverseMatrix;
      }
    }
  } else {
    std::vector<TextElement> elements = {};
    elements.reserve(entries.size());
    for (const auto& entry : entries) {
      elements.push_back({entry.node, entry.glyph});
    }
    LayoutContext localContext(fontConfig);
    auto result = TextLayout::Layout(elements, currentParams(), &localContext);
    std::vector<Text*> childText = {};
    std::vector<tgfx::Matrix> matrices = {};
    if (box != nullptr) {
      TextLayout::CollectTextElements(box->elements, childText, matrices, nullptr);
    }
    float paddingLeft = box != nullptr && !box->padding.isZero() ? box->padding.left : 0.0f;
    float paddingTop = box != nullptr && !box->padding.isZero() ? box->padding.top : 0.0f;
    for (size_t i = 0; i < entries.size(); ++i) {
      entryRuns[i] = result.extractLayoutRuns(entries[i].node);
      ApplyPaddingToRuns(entryRuns[i], paddingLeft, paddingTop);
      for (size_t j = 0; j < childText.size(); ++j) {
        if (childText[j] == entries[i].node) {
          matrices[j].invert(&entryInverses[i]);
          break;
        }
      }
    }
  }
  for (size_t i = 0; i < entries.size(); ++i) {
    auto& entry = entries[i];
    const auto& shapePath = entry.shapePath;
    auto textObject = shapePath == nullptr ? entry.target->getObject<tgfx::Text>() : nullptr;
    const auto& runs = entryRuns[i];
    const auto& inverse = entryInverses[i];
    const bool useEmbedded =
        runs.empty() && !entry.node->glyphRuns.empty() && entry.glyph.text == entry.node->text;
    if (runs.empty() && !useEmbedded && context != nullptr &&
        context->readTextResult(entry.node) == nullptr && !entry.glyph.text.empty()) {
      // A partial solve may omit this node. Only a completed, empty layout clears its content.
      continue;
    }
    TextBlobState nextState = TextBlobState::Empty;
    uint64_t signature = 0;
    if (!entry.glyph.text.empty()) {
      if (!runs.empty()) {
        nextState = TextBlobState::LayoutRuns;
        signature = LayoutRunsSignature(entry.glyph, inverse, runs);
      } else if (useEmbedded) {
        nextState = TextBlobState::Embedded;
        signature = EmbeddedSignature(entry.glyph.text, inverse);
      }
    }
    if (entry.hasBlobState && entry.blobState == nextState && entry.blobSignature == signature) {
      continue;
    }
    TextBlobBuildResult built = {};
    if (nextState != TextBlobState::Empty) {
      built = GlyphRunRenderer::BuildTextBlobForText(entry.node, runs, entry.glyph.text, inverse,
                                                     useEmbedded);
    }
    if (!built.hasSource) {
      if (shapePath != nullptr) {
        shapePath->setPath(tgfx::Path{});
      } else if (textObject != nullptr) {
        textObject->setTextBlob(nullptr);
      }
      entry.blobState = TextBlobState::Empty;
      entry.blobSignature = 0;
      entry.hasBlobState = true;
      continue;
    }
    if (shapePath != nullptr) {
      auto shape = tgfx::Shape::MakeFrom(built.blob);
      shapePath->setPath(shape != nullptr ? shape->getPath() : tgfx::Path{});
    } else if (textObject == nullptr) {
      auto created = tgfx::Text::Make(built.blob, built.anchors);
      if (created == nullptr) {
        continue;
      }
      auto pos = context != nullptr
                     ? entry.node->renderPosition(context, context->read(*entry.node))
                     : entry.node->renderPosition();
      float px = entry.hasPendingX ? entry.pendingX : pos.x;
      float py = entry.hasPendingY ? entry.pendingY : pos.y;
      created->setPosition({px, py});
      entry.target->setObject(created);
      AttachCreatedText(entry, created);
      entry.hasPendingX = false;
      entry.hasPendingY = false;
    } else {
      textObject->setTextBlob(built.blob, built.anchors);
    }
    entry.blobState = nextState;
    entry.blobSignature = signature;
    entry.hasBlobState = true;
  }
}

bool TextHolder::removeNode(const Node* node) {
  if (node == nullptr) {
    return entries.empty();
  }
  size_t writeIndex = 0;
  for (size_t i = 0; i < entries.size(); ++i) {
    if (static_cast<const Node*>(entries[i].node) == node) {
      continue;
    }
    if (writeIndex != i) {
      entries[writeIndex] = std::move(entries[i]);
    }
    ++writeIndex;
  }
  if (writeIndex < entries.size()) {
    entries.resize(writeIndex);
  }
  return entries.empty();
}

bool TextHolder::removeTarget(RuntimeTarget* target) {
  if (target == nullptr) {
    return entries.empty();
  }
  size_t writeIndex = 0;
  for (size_t i = 0; i < entries.size(); ++i) {
    if (entries[i].target == target) {
      continue;
    }
    if (writeIndex != i) {
      entries[writeIndex] = std::move(entries[i]);
    }
    ++writeIndex;
  }
  if (writeIndex < entries.size()) {
    entries.resize(writeIndex);
  }
  return entries.empty();
}

}  // namespace pagx
