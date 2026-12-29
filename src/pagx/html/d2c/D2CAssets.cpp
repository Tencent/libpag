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

#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CEmitter.h"
#include "pagx/nodes/Image.h"
#include "pagx/utils/Base64.h"

namespace pagx::d2c {
std::string Assets::rasterURL(const Data* png) {
  if (!error.empty()) return {};
  // Separate host renders can produce byte-identical PNGs at different placements.
  // The prepared page keeps every raster alive throughout this emission.
  std::string_view bytes(reinterpret_cast<const char*>(png->bytes()), png->size());
  auto [asset, first] = rasterURLs.try_emplace(bytes);
  if (first) {
    auto name = context.nextId("art") + ".png";
    if (!context.writeResource(name, png->bytes(), png->size(), &error)) return {};
    asset->second = context.staticImgUrlPrefix + name;
  }
  return asset->second;
}

std::string Assets::resolve(const Image* image) {
  if (!image || !error.empty()) return {};
  auto [it, inserted] = images.emplace(image, "");
  if (!inserted) return it->second;
  auto data = context.resources->imageBytes(image, &error);
  if (!data) return {};
  if (context.resources->supplied(image)) {
    auto [asset, first] = externalURLs.try_emplace(data.get());
    if (first) asset->second = context.writeImageAsset(image, data->bytes(), data->size(), &error);
    it->second = asset->second;
  } else {
    it->second = GetImageSrc(image, &context);
    error = context.zipWriteError;
  }
  // Adapters bake correction into the supplied bytes and consume its metadata. For a
  // direct asset, report remaining metadata once per image without interpreting its format.
  if (!it->second.empty() && image->customData.count("color-correction")) {
    auto message = "D2C copied image bytes without applying data-color-correction on image '" +
                   image->id + "'.";
    // A source can have multiple adjustments. Identify the delivered asset without logging pixels.
    message += IsDataUri(it->second) ? " Inline image." : " Output asset '" + it->second + "'.";
    if (context.report) context.report->diagnostics.push_back(message);
    else
      context.addWarning("HTMLExporter: warning: " + message);
  }
  return it->second;
}
}  // namespace pagx::d2c
