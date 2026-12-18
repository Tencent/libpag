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

#include "utils/PAGXTestUtils.h"
#include <cmath>
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGXDocument.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/ImageInfo.h"
#include "tgfx/core/Surface.h"
#include "utils/TestUtils.h"

namespace pag {

tgfx::Bitmap RenderTargetView(const std::shared_ptr<pagx::PAGXDocument>& document) {
  auto scene = pagx::PAGScene::Make(document);
  EXPECT_NE(scene, nullptr);
  if (scene == nullptr) {
    return {};
  }
  auto outputBounds = scene->getOutputBounds();
  EXPECT_TRUE(outputBounds.has_value());
  if (!outputBounds.has_value()) {
    return {};
  }
  int width = static_cast<int>(ceilf(outputBounds->width));
  int height = static_cast<int>(ceilf(outputBounds->height));
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  EXPECT_NE(surface, nullptr);
  if (surface == nullptr) {
    return {};
  }
  bool drawn = scene->draw(surface);
  EXPECT_TRUE(drawn);
  if (!drawn) {
    return {};
  }
  return MakeSnapshot(surface);
}

std::vector<uint8_t> ReadReferenceSurfacePixels(
    const std::shared_ptr<tgfx::Surface>& surface) {
  std::vector<uint8_t> pixels = {};
  if (surface == nullptr) {
    return pixels;
  }
  const auto width = surface->width();
  const auto height = surface->height();
  const size_t rowBytes = static_cast<size_t>(width) * 4;
  pixels.resize(rowBytes * static_cast<size_t>(height));
  auto info = tgfx::ImageInfo::Make(width, height, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied, rowBytes);
  if (!surface->readPixels(info, pixels.data())) {
    pixels.clear();
  }
  return pixels;
}

std::vector<uint8_t> ReadPAGXSurfacePixels(
    const std::shared_ptr<pagx::PAGSurface>& surface) {
  std::vector<uint8_t> pixels = {};
  if (surface == nullptr) {
    return pixels;
  }
  const size_t rowBytes = static_cast<size_t>(surface->width()) * 4;
  pixels.resize(rowBytes * static_cast<size_t>(surface->height()));
  if (!surface->readPixels(pixels.data(), rowBytes)) {
    pixels.clear();
  }
  return pixels;
}

int CountPixelDifferences(const std::vector<uint8_t>& first,
                          const std::vector<uint8_t>& second) {
  if (first.empty() || first.size() != second.size()) {
    return -1;
  }
  int count = 0;
  for (size_t index = 0; index + 3 < first.size(); index += 4) {
    if (first[index] != second[index] || first[index + 1] != second[index + 1] ||
        first[index + 2] != second[index + 2] || first[index + 3] != second[index + 3]) {
      count++;
    }
  }
  return count;
}

int CountOccurrences(const std::string& text, const std::string& token) {
  int count = 0;
  size_t position = text.find(token);
  while (position != std::string::npos) {
    count++;
    position = text.find(token, position + token.size());
  }
  return count;
}

}  // namespace pag
