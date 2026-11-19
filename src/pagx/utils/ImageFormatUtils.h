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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace tgfx {
class ColorSpace;
class Context;
class Data;
class Image;
class Surface;
}  // namespace tgfx

namespace pagx {

class Image;

enum class ResourceState { Ready, ValidEmpty, Missing, Invalid, Failed };

enum class ImageConsumer { ImagePattern, BitmapGlyph, ViewModelDefault };

/**
 * Bounds the encoded stream and the decoded RGBA pixel storage before allocation.
 */
struct ImageResourceLimits {
  size_t maxEncodedBytes = 64 * 1024 * 1024;
  size_t maxPixels = 16 * 1024 * 1024;
  size_t maxPixelBytes = 64 * 1024 * 1024;
};

/**
 * Owns one resolved image and its encoded stream so dimensions and emitted bytes stay consistent.
 * sourceIdentity identifies the selected source; consumers must not use a hash alone for equality.
 */
struct ResourceResult {
  ResourceState state = ResourceState::Missing;
  std::shared_ptr<tgfx::Data> encodedData = nullptr;
  std::string mimeType = {};
  std::shared_ptr<tgfx::Image> decodedImage = nullptr;
  int width = 0;
  int height = 0;
  std::shared_ptr<tgfx::ColorSpace> colorSpace = nullptr;
  uint64_t sourceIdentity = 0;
  std::string reason = {};
};

/**
 * Resolves the source used by consumer into owned bytes and validated decoded pixels. Only image
 * patterns select runtime images before authored bytes. context must be locked and compatible with
 * runtime GPU images; a missing or incompatible context returns Failed without using another source.
 */
ResourceResult ResolveImageResource(const Image* image, ImageConsumer consumer,
                                    const ImageResourceLimits& limits, tgfx::Context* context);

/**
 * Snapshots the actual image pixels to owned PNG bytes using an explicitly locked compatible context.
 */
ResourceResult SnapshotImageResource(const std::shared_ptr<tgfx::Image>& image,
                                     const ImageResourceLimits& limits, tgfx::Context* context);

/**
 * Reads an existing surface into owned PNG bytes after checking pixel and encoded allocation limits.
 */
ResourceResult SnapshotSurfaceResource(const std::shared_ptr<tgfx::Surface>& surface,
                                       const ImageResourceLimits& limits);

/**
 * Computes the PNG stream bound, including filtered rows, zlib framing and generated ICC metadata.
 * Returns false when the dimensions or any checked arithmetic cannot be represented.
 */
bool GetImagePNGEncodingBound(int width, int height, size_t* maxEncodedBytes);

/**
 * Checks decoded dimensions and the PNG encoding upper bound without allocating pixels.
 */
bool CheckImageResourceBudget(int width, int height, const ImageResourceLimits& limits,
                              bool encodePNG);

bool GetPNGDimensions(const uint8_t* data, size_t size, int* width, int* height);

bool GetPNGDimensionsFromPath(const std::string& path, int* width, int* height);

bool GetImagePNGDimensions(const Image* image, int* width, int* height);

bool GetJPEGDimensions(const uint8_t* data, size_t size, int* width, int* height);

bool GetWebPDimensions(const uint8_t* data, size_t size, int* width, int* height);

bool GetImageDimensions(const Image* image, int* width, int* height);

/**
 * Reads the physical DPI from a raw PNG byte stream. Returns false when the
 * stream is not PNG, the pHYs chunk is absent, or the unit is not meters.
 */
bool GetPNGDPI(const uint8_t* data, size_t size, float* dpiX, float* dpiY);

/**
 * Reads the physical DPI from a raw JPEG byte stream via the JFIF APP0
 * segment. Returns false when the stream is not JPEG or no JFIF density is
 * declared.
 */
bool GetJPEGDPI(const uint8_t* data, size_t size, float* dpiX, float* dpiY);

bool GetImageDPI(const Image* image, float* dpiX, float* dpiY);

bool IsJPEG(const uint8_t* data, size_t size);

bool IsWebP(const uint8_t* data, size_t size);

std::shared_ptr<tgfx::Data> ConvertWebPToPNG(const std::shared_ptr<tgfx::Data>& webpData);

std::shared_ptr<tgfx::Data> GetImageData(const Image* image);

}  // namespace pagx
