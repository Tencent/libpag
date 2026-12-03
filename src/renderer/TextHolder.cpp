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
#include <limits>
#include <variant>
#include "base/utils/Log.h"
#include "pagx/LayoutContext.h"
#include "pagx/runtime/MixUtils.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

static size_t FindInsertionIndex(const std::vector<std::shared_ptr<tgfx::VectorElement>>& elements,
                                 const TextInsertionSlot& slot) {
  for (size_t index = slot.index + 1; index < slot.order->elements.size(); ++index) {
    auto successor = slot.order->elements[index].lock();
    if (successor == nullptr) {
      continue;
    }
    auto found = std::find(elements.begin(), elements.end(), successor);
    if (found != elements.end()) {
      return static_cast<size_t>(std::distance(elements.begin(), found));
    }
  }
  return elements.size();
}

bool TextInsertionSlot::insert(const std::shared_ptr<tgfx::Text>& text) const {
  if (text == nullptr || order == nullptr || index >= order->elements.size()) {
    return false;
  }
  if (group != nullptr) {
    auto elements = group->elements();
    auto position = FindInsertionIndex(elements, *this);
    elements.insert(elements.begin() + static_cast<std::ptrdiff_t>(position), text);
    group->setElements(std::move(elements));
  } else if (layer != nullptr) {
    auto contents = layer->contents();
    auto position = FindInsertionIndex(contents, *this);
    contents.insert(contents.begin() + static_cast<std::ptrdiff_t>(position), text);
    layer->setContents(std::move(contents));
  } else {
    return false;
  }
  order->elements[index] = text;
  return true;
}

void TextHolder::addEntry(Text* node, RuntimeTarget* target, const TextGlyphParams& glyph,
                          const tgfx::Matrix& inverseMatrix, float paddingLeft, float paddingTop,
                          TextLayoutStatus status, const std::vector<tgfx::Point>& anchors,
                          const char* failureReason) {
  if (node == nullptr || target == nullptr) {
    return;
  }
  size_t anchorBytes = 0;
  if (!CheckedAllocationSize(anchors.size(), sizeof(tgfx::Point), &anchorBytes) ||
      anchorBytes > std::numeric_limits<size_t>::max() - 2 * sizeof(TextHolderEntry) ||
      !storage->grow(anchorBytes + 2 * sizeof(TextHolderEntry))) {
    fail(node, "text-layout-failed");
    return;
  }
  TextHolderEntry entry = {};
  entry.node = node;
  entry.target = target;
  entry.glyph = CopyGlyphParams(glyph);
  entry.status = entry.glyph.valid ? status : TextLayoutStatus::Failed;
  entry.failureReason = entry.glyph.valid ? failureReason : "text-layout-failed";
  entry.anchors = anchors;
  entry.inverseMatrix = inverseMatrix;
  entry.paddingLeft = paddingLeft;
  entry.paddingTop = paddingTop;
  entries.push_back(std::move(entry));
  updateStatus();
}

TextHolderEntry* TextHolder::findEntry(Text* node) {
  for (auto& entry : entries) {
    if (entry.node == node) {
      return &entry;
    }
  }
  return nullptr;
}

const TextHolderEntry* TextHolder::findEntry(Text* node) const {
  for (const auto& entry : entries) {
    if (entry.node == node) {
      return &entry;
    }
  }
  return nullptr;
}

void TextHolder::setInsertionSlot(Text* node, const TextInsertionSlot& slot) {
  auto* entry = findEntry(node);
  if (entry != nullptr) {
    entry->insertion = slot;
  }
}

// Unchanged hold values do not schedule another reshape, while failed flushes remain observable.
bool TextHolder::apply(Text* node, const std::string& channel, const KeyValue& value, float mix) {
  auto* entry = findEntry(node);
  if (entry == nullptr || !std::isfinite(mix)) {
    return false;
  }
  auto& glyph = entry->glyph;
  if (channel == "fontSize") {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr || !std::isfinite(*v) || *v < 0) {
      return false;
    }
    auto mixed = MixFloat(glyph.fontSize, *v, mix);
    if (!std::isfinite(mixed) || mixed < 0) {
      return false;
    }
    if (mixed == glyph.fontSize) {
      return true;
    }
    glyph.fontSize = mixed;
  } else if (channel == "letterSpacing") {
    const auto* v = std::get_if<float>(&value);
    if (v == nullptr || !std::isfinite(*v)) {
      return false;
    }
    auto mixed = MixFloat(glyph.letterSpacing, *v, mix);
    if (!std::isfinite(mixed)) {
      return false;
    }
    if (mixed == glyph.letterSpacing) {
      return true;
    }
    glyph.letterSpacing = mixed;
  } else if (channel == "text" || channel == "fontFamily" || channel == "fontStyle") {
    const auto* v = std::get_if<std::string>(&value);
    if (v == nullptr) {
      return false;
    }
    auto* current = channel == "text"         ? &glyph.text
                    : channel == "fontFamily" ? &glyph.fontFamily
                                              : &glyph.fontStyle;
    if (*v == *current) {
      return true;
    }
    if (!SetGlyphParamsString(glyph, channel, *v)) {
      return false;
    }
  } else if (channel == "fauxBold" || channel == "fauxItalic") {
    const auto* v = std::get_if<bool>(&value);
    if (v == nullptr) {
      return false;
    }
    auto* current = channel == "fauxBold" ? &glyph.fauxBold : &glyph.fauxItalic;
    if (*v == *current) {
      return true;
    }
    *current = *v;
  } else {
    return false;
  }
  dirty = true;
  return true;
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

bool TextHolder::fail(Text* node, const char* reason) {
  lastStatus = TextLayoutStatus::Failed;
  failureNode = node;
  failureCode = reason;
  for (auto& entry : entries) {
    entry.status = TextLayoutStatus::Failed;
    entry.failureReason = reason;
    auto text = entry.target->getObject<tgfx::Text>();
    if (text != nullptr) {
      text->clearTextBlob();
    }
  }
  LOGE("TextHolder::flush: %s for Text '%s'.", reason, node != nullptr ? node->id.c_str() : "");
  return false;
}

void TextHolder::updateStatus() {
  lastStatus = TextLayoutStatus::ValidEmpty;
  failureNode = nullptr;
  failureCode = nullptr;
  for (const auto& entry : entries) {
    if (entry.status == TextLayoutStatus::Failed ||
        entry.status == TextLayoutStatus::Uninitialized) {
      lastStatus = TextLayoutStatus::Failed;
      failureNode = entry.node;
      failureCode = entry.failureReason;
      return;
    }
    if (entry.status == TextLayoutStatus::Ready) {
      lastStatus = TextLayoutStatus::Ready;
    }
  }
}

// Prepare all blobs before replacing any of them, so a shared layout never exposes a partial frame.
bool TextHolder::flush(FontConfig* fontConfig) {
  if (!dirty) {
    return lastStatus != TextLayoutStatus::Failed;
  }
  dirty = false;
  auto budget = GetAllocationBudget();
  ScopedAllocationBudget allocationScope(budget);
  AllocationReservation working(budget, AllocationKind::WorkingBytes);
  size_t bytes = 0;
  if (!CheckedAllocationSize(entries.size(), 2 * sizeof(TextElement) + 256, &bytes) ||
      !working.resize(bytes)) {
    return fail(entries.empty() ? nullptr : entries.front().node, "text-layout-failed");
  }
  std::vector<TextElement> elements = {};
  elements.reserve(entries.size());
  for (const auto& entry : entries) {
    elements.push_back({entry.node, CopyGlyphParams(entry.glyph)});
  }
  LayoutContext context(fontConfig);
  auto result = TextLayout::Layout(elements, params, &context, false);
  if (result.status == TextLayoutStatus::Failed) {
    return fail(result.failedText, "text-layout-failed");
  }
  struct PendingUpdate {
    TextHolderEntry* entry = nullptr;
    GlyphRunRenderer::BuildResult glyphs = {};
    std::shared_ptr<tgfx::Text> created = nullptr;
  };
  std::vector<PendingUpdate> updates = {};
  updates.reserve(entries.size());
  for (auto& entry : entries) {
    auto state = result.getTextStatus(entry.node);
    if (state == TextLayoutStatus::Uninitialized) {
      return fail(entry.node, "text-layout-missing");
    }
    auto runs = result.extractLayoutRuns(entry.node);
    ApplyPaddingToRuns(runs, entry.paddingLeft, entry.paddingTop);
    auto glyphs = GlyphRunRenderer::BuildTextBlobFromLayoutRuns(runs, entry.inverseMatrix);
    if (glyphs.status == TextLayoutStatus::Failed ||
        (state == TextLayoutStatus::Ready && glyphs.status != TextLayoutStatus::Ready)) {
      return fail(entry.node, "text-blob-failed");
    }
    glyphs.anchors = entry.anchors;
    auto current = entry.target->getObject<tgfx::Text>();
    if (current != nullptr && !current->anchors().empty()) {
      glyphs.anchors = current->anchors();
    }
    if (glyphs.textBlob != nullptr && !glyphs.anchors.empty()) {
      size_t glyphCount = 0;
      for (const auto& run : *glyphs.textBlob) {
        glyphCount += run.glyphCount;
      }
      glyphs.anchors.resize(glyphCount, tgfx::Point::Zero());
    }
    PendingUpdate update = {};
    update.entry = &entry;
    update.glyphs = std::move(glyphs);
    if (entry.target->rawObject() == nullptr && update.glyphs.status == TextLayoutStatus::Ready) {
      update.created = tgfx::Text::Make(update.glyphs.textBlob, update.glyphs.anchors);
      KeyValue x = {};
      KeyValue y = {};
      if (update.created == nullptr || !entry.target->read("x", &x) ||
          !entry.target->read("y", &y)) {
        return fail(entry.node, "text-blob-failed");
      }
      const auto* positionX = std::get_if<float>(&x);
      const auto* positionY = std::get_if<float>(&y);
      if (positionX == nullptr || positionY == nullptr) {
        return fail(entry.node, "text-position-failed");
      }
      update.created->setPosition({*positionX, *positionY});
      update.created->setSourceTag(entry.node);
    }
    updates.push_back(std::move(update));
  }
  for (auto& update : updates) {
    auto& entry = *update.entry;
    if (update.created != nullptr) {
      if (!entry.insertion.insert(update.created)) {
        return fail(entry.node, "text-insertion-failed");
      }
      entry.target->setObject(update.created);
    }
    auto text = entry.target->getObject<tgfx::Text>();
    if (text != nullptr) {
      if (update.glyphs.status == TextLayoutStatus::ValidEmpty) {
        text->clearTextBlob();
      } else {
        text->setTextBlob(update.glyphs.textBlob, std::move(update.glyphs.anchors));
      }
    }
    entry.status = update.glyphs.status;
    entry.failureReason = nullptr;
  }
  updateStatus();
  return lastStatus != TextLayoutStatus::Failed;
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
    dirty = !entries.empty();
    updateStatus();
  }
  return entries.empty();
}

}  // namespace pagx
