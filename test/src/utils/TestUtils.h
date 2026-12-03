/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2021 Tencent. All rights reserved.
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

#include "Baseline.h"
#include "base/PAGTest.h"
#include "base/utils/TGFXCast.h"
#include "pag/pag.h"
#include "tgfx/core/Clock.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Pixmap.h"
#include "utils/Baseline.h"
#include "utils/OffscreenSurface.h"
#include "utils/ProjectPath.h"
#include "utils/Semaphore.h"

#ifdef TGFX_USE_OPENGL
#include "tgfx/gpu/opengl/GLTypes.h"
#endif

namespace pagx {
class PAGSurface;
}  // namespace pagx

namespace tgfx {
class Surface;
}  // namespace tgfx

namespace pag {
/**
 * Unregisters a test font when the scope exits, including early returns from fatal assertions.
 * Use only with font aliases that are not already registered by another owner.
 */
class ScopedFontRegistration {
 public:
  explicit ScopedFontRegistration(const PAGFont& font) : font(font) {
  }

  ~ScopedFontRegistration() {
    PAGFont::UnregisterFont(font);
  }

  ScopedFontRegistration(const ScopedFontRegistration&) = delete;
  ScopedFontRegistration& operator=(const ScopedFontRegistration&) = delete;

 private:
  PAGFont font;
};

std::string ToString(Frame frame);

#ifdef TGFX_USE_OPENGL
BackendTexture ToBackendTexture(const tgfx::GLTextureInfo& texture, int width, int height);
bool CreateGLTexture(tgfx::Context* context, int width, int height, tgfx::GLTextureInfo* texture);
#endif

std::vector<std::string> GetAllPAGFiles(const std::string& path);

tgfx::Bitmap MakeSnapshot(std::shared_ptr<PAGSurface> pagSurface);

/**
 * Reads a tgfx surface into a bitmap. Returns an empty bitmap when the surface is null, the
 * bitmap cannot be allocated, or the readback fails.
 */
tgfx::Bitmap MakeSnapshot(std::shared_ptr<tgfx::Surface> surface);

/**
 * Reads a PAGX surface into a bitmap. Returns an empty bitmap when the surface is null, the
 * bitmap cannot be allocated, or the readback fails.
 */
tgfx::Bitmap MakeSnapshot(std::shared_ptr<pagx::PAGSurface> surface);

/**
 * Counts pixels differing by more than 8 levels in any channel inside the given rect.
 * Returns -1 when the bitmaps cannot be compared.
 */
int CountDifferentPixelsInRect(const tgfx::Bitmap& first, const tgfx::Bitmap& second, int left,
                               int top, int right, int bottom);

/**
 * Counts pixels differing by more than 8 levels in any channel.
 * Returns -1 when the bitmaps cannot be compared.
 */
int CountDifferentPixels(const tgfx::Bitmap& first, const tgfx::Bitmap& second);

std::shared_ptr<PAGLayer> GetLayer(std::shared_ptr<PAGComposition> root, LayerType type,
                                   int& targetIndex);

std::shared_ptr<PAGFile> LoadPAGFile(const std::string& path);

std::shared_ptr<tgfx::ImageCodec> MakeImageCodec(const std::string& path);

std::shared_ptr<tgfx::Image> MakeImage(const std::string& path);

std::shared_ptr<PAGImage> MakePAGImage(const std::string& path);

std::shared_ptr<tgfx::Data> ReadFile(const std::string& path);

void SaveImage(const tgfx::Bitmap& bitmap, const std::string& key);

void SaveImage(const tgfx::Pixmap& pixmap, const std::string& key);

void RemoveImage(const std::string& key);
}  // namespace pag
