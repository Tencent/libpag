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
//  license is distributed on an "AS IS" basis, without WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions and
//  limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <unordered_set>
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ViewModelProperty.h"

namespace pagx {

// The authoring XML has no fields for the v4 bitmap storage transform. Keep that part of
// the working copy by resource identity, including anonymous images in decoded documents.
struct PAGDocumentSnapshot {
  std::string xml;
  std::vector<std::pair<std::string, const Image*>> storedImages;

  explicit PAGDocumentSnapshot(PAGXDocument* source) {
    std::unordered_set<std::string> ids;
    std::unordered_set<Image*> defaults;
    for (const auto& node : source->nodes) {
      // A property can only refer to an image by id in XML, even if its pattern is inline.
      if (node->nodeType() == NodeType::ViewModelProperty) {
        defaults.insert(static_cast<ViewModelProperty*>(node.get())->defaultImage);
      }
      if (!node->id.empty()) {
        ids.insert(node->id);
      }
    }
    std::vector<Image*> anonymous;
    size_t index = 0;
    for (const auto& node : source->nodes) {
      if (node->nodeType() != NodeType::Image) {
        continue;
      }
      auto* image = static_cast<Image*>(node.get());
      if (!image->isSequence && !image->logicalWidth && !image->logicalHeight &&
          !defaults.count(image)) {
        continue;
      }
      if (image->id.empty()) {
        do {
          image->id = "pag-v4-image-" + std::to_string(index++);
        } while (ids.count(image->id));
        anonymous.push_back(image);
      }
      if (!image->isSequence) {
        storedImages.emplace_back(image->id, image);
      }
    }
    xml = PAGXExporter::ToXML(*source);
    for (auto* image : anonymous) {
      image->id.clear();
    }
  }

  std::shared_ptr<PAGXDocument> restore() const {
    auto copy = PAGXImporter::FromXML(xml);
    if (!copy) {
      return nullptr;
    }
    for (const auto& [id, source] : storedImages) {
      auto* image = copy->findNode<Image>(id);
      if (!image) {
        return nullptr;
      }
      image->logicalWidth = source->logicalWidth;
      image->logicalHeight = source->logicalHeight;
      image->scaleFactor = source->scaleFactor;
      image->offsetX = source->offsetX;
      image->offsetY = source->offsetY;
    }
    return copy;
  }

  // Sub-documents with identical XML but different source rectangles cannot share a template.
  std::string identity() const {
    auto key = xml;
    for (const auto& [id, image] : storedImages) {
      key += '\0';
      key += id;
      key += '\0';
      auto append = [&](auto value) {
        key.append(reinterpret_cast<const char*>(&value), sizeof(value));
      };
      append(image->logicalWidth);
      append(image->logicalHeight);
      append(image->scaleFactor);
      append(image->offsetX);
      append(image->offsetY);
    }
    return key;
  }
};

}  // namespace pagx
