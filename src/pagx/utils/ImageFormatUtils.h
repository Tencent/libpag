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
#include "pagx/utils/AllocationBudget.h"

namespace tgfx {
class ColorSpace;
class Context;
class Data;
class Image;
class ImageCodec;
class Surface;
}  // namespace tgfx

namespace pagx {

class Image;
class PAGXDocument;

enum class ResourceState { Ready, ValidEmpty, Missing, Invalid, Failed };

enum class ImageConsumer { ImagePattern, BitmapGlyph, ViewModelDefault };

enum class ResourceSourceKind {
  Empty,
  AuthoredData,
  DataURI,
  File,
  RuntimeImage,
  SnapshotImage,
  SnapshotSurface
};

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
  std::shared_ptr<tgfx::Image> actualImage = nullptr;
  std::shared_ptr<tgfx::ImageCodec> decodedCodec = nullptr;
  ResourceSourceKind sourceKind = ResourceSourceKind::Empty;
  const Image* sourceImage = nullptr;
  const void* actualSourceIdentity = nullptr;
  const PAGXDocument* ownerDocument = nullptr;
  uint64_t generation = 0;
  int width = 0;
  int height = 0;
  std::shared_ptr<tgfx::ColorSpace> colorSpace = nullptr;
  uint64_t sourceIdentity = 0;
  std::string reason = {};
};

/** Owns immutable resource and data-URI products for one export and its source consumers. */
class ImageResourceCache {
 public:
  explicit ImageResourceCache(std::shared_ptr<AllocationBudget> budget);
  ~ImageResourceCache();

  ImageResourceCache(const ImageResourceCache&) = delete;
  ImageResourceCache& operator=(const ImageResourceCache&) = delete;

  /**
   * Resolves consumer priority once per source, context document and generation. Image patterns
   * reuse complete authored bytes without a context, including when a texture-backed runtime image
   * also exists; only a source with no authored bytes falls back to its runtime image.
   */
  std::shared_ptr<const ResourceResult> resolve(const Image* image, ImageConsumer consumer,
                                                const ImageResourceLimits& limits,
                                                tgfx::Context* context,
                                                const PAGXDocument* ownerDocument = nullptr,
                                                uint64_t generation = 0);

  /** Snapshots an actual image; GPU compatibility is checked even when the cache already owns bytes. */
  std::shared_ptr<const ResourceResult> snapshot(const std::shared_ptr<tgfx::Image>& image,
                                                 const ImageResourceLimits& limits,
                                                 tgfx::Context* context, uint64_t generation = 0);

  /** Caches one immutable surface generation; the producer must advance generation after drawing. */
  std::shared_ptr<const ResourceResult> snapshotSurface(
      const std::shared_ptr<tgfx::Surface>& surface, const ImageResourceLimits& limits,
      uint64_t generation);

  /** Returns the same owned MIME/data URI without repeating encoding or Base64 expansion. */
  std::shared_ptr<const std::string> dataURI(const std::shared_ptr<const ResourceResult>& resource);

  const std::shared_ptr<AllocationBudget>& allocationBudget() const;

  /** Reports the first resolved missing, invalid or failed source independently of diagnostic sinks. */
  std::shared_ptr<const ResourceResult> firstFailure() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl{nullptr};
};

/** Borrows a session-owned resource cache through nested source builders and exporters. */
class ScopedImageResourceCache {
 public:
  explicit ScopedImageResourceCache(std::shared_ptr<ImageResourceCache> cache,
                                    tgfx::Context* lockedContext = nullptr,
                                    const PAGXDocument* ownerDocument = nullptr)
      : previous(CurrentSlot()), previousContext(CurrentContextSlot()),
        previousDocument(CurrentDocumentSlot()) {
    CurrentSlot() = std::move(cache);
    CurrentContextSlot() = lockedContext;
    CurrentDocumentSlot() = ownerDocument;
  }

  ~ScopedImageResourceCache() {
    CurrentSlot() = std::move(previous);
    CurrentContextSlot() = previousContext;
    CurrentDocumentSlot() = previousDocument;
  }

  ScopedImageResourceCache(const ScopedImageResourceCache&) = delete;
  ScopedImageResourceCache& operator=(const ScopedImageResourceCache&) = delete;

  static std::shared_ptr<ImageResourceCache> Current() {
    return CurrentSlot();
  }

  static tgfx::Context* CurrentContext() {
    return CurrentContextSlot();
  }

  static const PAGXDocument* CurrentDocument() {
    return CurrentDocumentSlot();
  }

 private:
  static std::shared_ptr<ImageResourceCache>& CurrentSlot() {
    static thread_local std::shared_ptr<ImageResourceCache> cache = nullptr;
    return cache;
  }

  static tgfx::Context*& CurrentContextSlot() {
    static thread_local tgfx::Context* context = nullptr;
    return context;
  }

  static const PAGXDocument*& CurrentDocumentSlot() {
    static thread_local const PAGXDocument* document = nullptr;
    return document;
  }

  std::shared_ptr<ImageResourceCache> previous = nullptr;
  tgfx::Context* previousContext = nullptr;
  const PAGXDocument* previousDocument = nullptr;
};

/**
 * Resolves the source used by consumer into owned bytes and validated decoded pixels. Image
 * patterns always prefer complete authored bytes, even when a texture-backed runtime image exists;
 * the runtime image is only used when the source has no authored stream and a locked context is
 * available.
 */
ResourceResult ResolveImageResource(const Image* image, ImageConsumer consumer,
                                    const ImageResourceLimits& limits, tgfx::Context* context);

/**
 * Snapshots the actual image pixels to owned PNG bytes using an explicitly locked compatible context.
 */
ResourceResult SnapshotImageResource(const std::shared_ptr<tgfx::Image>& image,
                                     const ImageResourceLimits& limits, tgfx::Context* context);

/** Encodes a top-left-oriented CPU image codec to owned PNG bytes without a GPU context. */
ResourceResult EncodeImageCodecAsPNG(const tgfx::ImageCodec& codec,
                                     const ImageResourceLimits& limits);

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
