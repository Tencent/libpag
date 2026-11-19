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

#include "pagx/utils/ImageFormatUtils.h"
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <new>
#include "pagx/nodes/Image.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageMime.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Surface.h"

namespace pagx {

static const uint8_t PNG_SIGNATURE[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

static ResourceResult ResourceError(ResourceState state, const char* reason) {
  ResourceResult result = {};
  result.state = state;
  result.reason = reason;
  return result;
}

static uint64_t ImageSourceIdentity(const std::shared_ptr<tgfx::Data>& data) {
  uint64_t hash = 14695981039346656037ULL;
  for (size_t index = 0; index < data->size(); ++index) {
    hash ^= data->bytes()[index];
    hash *= 1099511628211ULL;
  }
  return hash;
}

static bool AddImageResourceBytes(size_t bytes, size_t* total) {
  if (bytes > std::numeric_limits<size_t>::max() - *total) {
    return false;
  }
  *total += bytes;
  return true;
}

static bool GetPNGZlibBound(size_t bytes, size_t* bound) {
  auto result = bytes;
  if (!AddImageResourceBytes(bytes / 8 + (bytes % 8 != 0), &result) ||
      !AddImageResourceBytes(bytes / 64 + (bytes % 64 != 0), &result) ||
      !AddImageResourceBytes(11, &result)) {
    return false;
  }
  *bound = result;
  return true;
}

// The generated ICC profile has nine tags, four XYZ records, one shared analytic TRC and bounded
// copyright/description text. The encoder never copies an arbitrary source ICC profile.
bool GetImagePNGEncodingBound(int width, int height, size_t* maxEncodedBytes) {
  if (!tgfx::ImageInfo::IsValidSize(width, height) || maxEncodedBytes == nullptr) {
    return false;
  }
  auto w = static_cast<size_t>(width);
  auto h = static_cast<size_t>(height);
  if (w > std::numeric_limits<size_t>::max() / h / 4) {
    return false;
  }
  auto rawBytes = w * h * 4;
  if (!AddImageResourceBytes(h, &rawBytes)) {
    return false;
  }
  size_t compressedBytes = 0;
  if (!GetPNGZlibBound(rawBytes, &compressedBytes)) {
    return false;
  }
  constexpr size_t PNG_IDAT_BUFFER_BYTES = 8192;
  constexpr size_t PNG_CHUNK_FRAME_BYTES = 12;
  constexpr size_t ICC_HEADER_BYTES = 132;
  constexpr size_t ICC_TAG_TABLE_BYTES = 9 * 12;
  constexpr size_t ICC_XYZ_BYTES = 4 * 20;
  constexpr size_t ICC_ANALYTIC_TRC_BYTES = 40;
  constexpr size_t ICC_COPYRIGHT_BYTES = (28 + 2 * 17 + 3) / 4 * 4;
  constexpr size_t ICC_DESCRIPTION_BYTES = (28 + 2 * 37 + 3) / 4 * 4;
  constexpr size_t ICC_PROFILE_BYTES = ICC_HEADER_BYTES + ICC_TAG_TABLE_BYTES + ICC_XYZ_BYTES +
                                       ICC_ANALYTIC_TRC_BYTES + ICC_COPYRIGHT_BYTES +
                                       ICC_DESCRIPTION_BYTES;
  constexpr size_t PNG_FIXED_METADATA_BYTES = 8 + 25 + 12 + 16 + 16 + 44 + 13;
  constexpr size_t PNG_ICC_FRAME_BYTES = 12 + 4 + 1 + 1;
  size_t compressedICCBytes = 0;
  if (!GetPNGZlibBound(ICC_PROFILE_BYTES, &compressedICCBytes)) {
    return false;
  }
  auto chunkCount = compressedBytes / PNG_IDAT_BUFFER_BYTES + 1;
  if (chunkCount > std::numeric_limits<size_t>::max() / PNG_CHUNK_FRAME_BYTES ||
      !AddImageResourceBytes(chunkCount * PNG_CHUNK_FRAME_BYTES, &compressedBytes) ||
      !AddImageResourceBytes(PNG_FIXED_METADATA_BYTES, &compressedBytes) ||
      !AddImageResourceBytes(PNG_ICC_FRAME_BYTES, &compressedBytes) ||
      !AddImageResourceBytes(compressedICCBytes, &compressedBytes)) {
    return false;
  }
  *maxEncodedBytes = compressedBytes;
  return true;
}

bool CheckImageResourceBudget(int width, int height, const ImageResourceLimits& limits,
                              bool encodePNG) {
  if (!tgfx::ImageInfo::IsValidSize(width, height)) {
    return false;
  }
  auto w = static_cast<size_t>(width);
  auto h = static_cast<size_t>(height);
  if (w > limits.maxPixels / h || w > limits.maxPixelBytes / h / 4) {
    return false;
  }
  if (!encodePNG) {
    return true;
  }
  size_t encodedBytes = 0;
  return GetImagePNGEncodingBound(width, height, &encodedBytes) &&
         encodedBytes <= limits.maxEncodedBytes;
}

static uint16_t ReadBE16(const uint8_t* data);
static uint32_t ReadBE32(const uint8_t* data);

static bool IsCompletePNG(const uint8_t* bytes, size_t size) {
  if (size < 8 || std::memcmp(bytes, PNG_SIGNATURE, 8) != 0) {
    return false;
  }
  size_t offset = 8;
  bool hasHeader = false;
  bool hasPixels = false;
  while (size - offset >= 12) {
    auto length = static_cast<size_t>(ReadBE32(bytes + offset));
    if (length > size - offset - 12) {
      return false;
    }
    auto tag = bytes + offset + 4;
    if (!hasHeader) {
      if (length != 13 || std::memcmp(tag, "IHDR", 4) != 0) {
        return false;
      }
      hasHeader = true;
    } else if (std::memcmp(tag, "IDAT", 4) == 0) {
      hasPixels = true;
    } else if (std::memcmp(tag, "IEND", 4) == 0) {
      return length == 0 && hasPixels;
    }
    offset += length + 12;
  }
  return false;
}

static bool IsCompleteJPEG(const uint8_t* bytes, size_t size) {
  if (size < 2 || bytes[0] != 0xFF || bytes[1] != 0xD8) {
    return false;
  }
  size_t offset = 2;
  bool hasScan = false;
  while (offset < size) {
    if (bytes[offset++] != 0xFF) {
      return false;
    }
    while (offset < size && bytes[offset] == 0xFF) {
      ++offset;
    }
    if (offset == size) {
      return false;
    }
    auto marker = bytes[offset++];
    if (marker == 0xD9) {
      return hasScan;
    }
    if (marker == 0 || marker == 0xD8) {
      return false;
    }
    if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
      continue;
    }
    if (size - offset < 2) {
      return false;
    }
    auto length = static_cast<size_t>(ReadBE16(bytes + offset));
    if (length < 2 || length > size - offset) {
      return false;
    }
    offset += length;
    if (marker != 0xDA) {
      continue;
    }
    hasScan = true;
    while (offset < size) {
      if (bytes[offset] != 0xFF) {
        ++offset;
        continue;
      }
      auto markerOffset = offset++;
      while (offset < size && bytes[offset] == 0xFF) {
        ++offset;
      }
      if (offset == size) {
        return false;
      }
      auto scanMarker = bytes[offset];
      if (scanMarker == 0 || (scanMarker >= 0xD0 && scanMarker <= 0xD7)) {
        ++offset;
        continue;
      }
      offset = markerOffset;
      break;
    }
  }
  return false;
}

static bool IsCompleteWebP(const uint8_t* bytes, size_t size) {
  if (size < 12 || std::memcmp(bytes, "RIFF", 4) != 0 || std::memcmp(bytes + 8, "WEBP", 4) != 0) {
    return false;
  }
  auto declaredSize = static_cast<size_t>(bytes[4]) | (static_cast<size_t>(bytes[5]) << 8) |
                      (static_cast<size_t>(bytes[6]) << 16) | (static_cast<size_t>(bytes[7]) << 24);
  if (declaredSize < 4 || declaredSize > size - 8) {
    return false;
  }
  auto end = declaredSize + 8;
  size_t offset = 12;
  while (end - offset >= 8) {
    auto length = static_cast<size_t>(bytes[offset + 4]) |
                  (static_cast<size_t>(bytes[offset + 5]) << 8) |
                  (static_cast<size_t>(bytes[offset + 6]) << 16) |
                  (static_cast<size_t>(bytes[offset + 7]) << 24);
    if (length > end - offset - 8) {
      return false;
    }
    offset += length + 8;
    if (length % 2 != 0) {
      if (offset == end) {
        return false;
      }
      ++offset;
    }
  }
  return offset == end;
}

static bool IsCompleteImageStream(const std::shared_ptr<tgfx::Data>& data, const char* mime) {
  if (std::strcmp(mime, "image/png") == 0) {
    return IsCompletePNG(data->bytes(), data->size());
  }
  if (std::strcmp(mime, "image/jpeg") == 0) {
    return IsCompleteJPEG(data->bytes(), data->size());
  }
  if (std::strcmp(mime, "image/webp") == 0) {
    return IsCompleteWebP(data->bytes(), data->size());
  }
  if (std::strcmp(mime, "image/gif") == 0) {
    return data->size() >= 14 && data->bytes()[data->size() - 1] == 0x3B;
  }
  return true;
}

static ResourceResult DecodeOwnedImage(std::shared_ptr<tgfx::Data> data,
                                       const ImageResourceLimits& limits) {
  if (data == nullptr) {
    return ResourceError(ResourceState::Failed, "Image byte ownership allocation failed.");
  }
  if (data->size() == 0) {
    return ResourceError(ResourceState::Invalid, "Image bytes are empty.");
  }
  if (data->size() > limits.maxEncodedBytes) {
    return ResourceError(ResourceState::Failed, "Image encoded byte budget exceeded.");
  }
  auto mime = DetectImageMime(data->bytes(), data->size());
  if (mime == nullptr || !IsCompleteImageStream(data, mime)) {
    return ResourceError(ResourceState::Invalid,
                         "Image encoded stream is incomplete or unrecognized.");
  }
  auto codec = tgfx::ImageCodec::MakeFrom(data);
  if (codec == nullptr) {
    return ResourceError(ResourceState::Invalid, "Image codec rejected the encoded stream.");
  }
  if (!CheckImageResourceBudget(codec->width(), codec->height(), limits, false)) {
    return ResourceError(ResourceState::Failed, "Image decoded pixel budget exceeded.");
  }
  tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false, codec->colorSpace());
  if (bitmap.isEmpty()) {
    return ResourceError(ResourceState::Failed, "Image pixel allocation failed.");
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return ResourceError(ResourceState::Invalid, "Image pixel decoding failed.");
  }
  auto decoded = tgfx::Image::MakeFrom(bitmap);
  if (decoded != nullptr) {
    decoded = decoded->makeOriented(codec->orientation());
  }
  if (decoded == nullptr) {
    return ResourceError(ResourceState::Failed, "Decoded image creation failed.");
  }
  ResourceResult result = {};
  result.state = ResourceState::Ready;
  result.encodedData = std::move(data);
  result.mimeType = mime;
  result.decodedImage = std::move(decoded);
  result.width = result.decodedImage->width();
  result.height = result.decodedImage->height();
  result.colorSpace = result.decodedImage->colorSpace();
  result.sourceIdentity = ImageSourceIdentity(result.encodedData);
  return result;
}

static bool HasDataURIScheme(const std::string& source) {
  constexpr char DATA_SCHEME[] = "data:";
  if (source.size() < sizeof(DATA_SCHEME) - 1) {
    return false;
  }
  for (size_t index = 0; index < sizeof(DATA_SCHEME) - 1; ++index) {
    if (std::tolower(static_cast<unsigned char>(source[index])) != DATA_SCHEME[index]) {
      return false;
    }
  }
  return true;
}

static ResourceResult ReadDataURIResource(const std::string& source,
                                          const ImageResourceLimits& limits) {
  auto comma = source.find(',');
  if (comma == std::string::npos || comma == source.size() - 1) {
    return ResourceError(ResourceState::Invalid, "Image data URI has no payload.");
  }
  if (comma < 7 || source.compare(comma - 7, 7, ";base64") != 0) {
    return ResourceError(ResourceState::Invalid, "Image data URI is not base64 encoded.");
  }
  auto payloadSize = source.size() - comma - 1;
  if (payloadSize % 4 != 0) {
    return ResourceError(ResourceState::Invalid, "Image data URI base64 length is invalid.");
  }
  auto padding = source.back() == '=' ? size_t{1} : size_t{0};
  if (payloadSize > 1 && source[source.size() - 2] == '=') {
    ++padding;
  }
  if (payloadSize / 4 > std::numeric_limits<size_t>::max() / 3 ||
      payloadSize / 4 * 3 - padding > limits.maxEncodedBytes) {
    return ResourceError(ResourceState::Failed, "Image data URI byte budget exceeded.");
  }
  for (size_t index = comma + 1; index < source.size() - padding; ++index) {
    if (source[index] == '=') {
      return ResourceError(ResourceState::Invalid, "Image data URI base64 padding is invalid.");
    }
  }
  auto data = DecodeBase64DataURI(source);
  if (data == nullptr) {
    return ResourceError(ResourceState::Invalid, "Image data URI decoding failed.");
  }
  return DecodeOwnedImage(tgfx::Data::MakeWithCopy(data->bytes(), data->size()), limits);
}

static ResourceResult ReadFileResource(const std::string& source,
                                       const ImageResourceLimits& limits) {
  if (source.find("://") != std::string::npos) {
    return ResourceError(ResourceState::Missing, "External image bytes were not supplied.");
  }
  std::ifstream stream(source, std::ios::binary | std::ios::ate);
  if (!stream) {
    return ResourceError(ResourceState::Missing, "Image file is unavailable.");
  }
  auto end = stream.tellg();
  if (end < 0) {
    return ResourceError(ResourceState::Failed, "Image file size could not be read.");
  }
  auto length = static_cast<uintmax_t>(end);
  if (length == 0) {
    return ResourceError(ResourceState::Invalid, "Image file is empty.");
  }
  if (length > limits.maxEncodedBytes ||
      length > static_cast<uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
    return ResourceError(ResourceState::Failed, "Image file byte budget exceeded.");
  }
  auto size = static_cast<size_t>(length);
  std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[size]);
  if (bytes == nullptr) {
    return ResourceError(ResourceState::Failed, "Image file byte allocation failed.");
  }
  stream.seekg(0);
  if (!stream.read(reinterpret_cast<char*>(bytes.get()), static_cast<std::streamsize>(size))) {
    return ResourceError(ResourceState::Failed, "Image file reading failed.");
  }
  auto data = tgfx::Data::MakeAdopted(bytes.release(), size);
  return DecodeOwnedImage(std::move(data), limits);
}

ResourceResult ResolveImageResource(const Image* image, ImageConsumer consumer,
                                    const ImageResourceLimits& limits, tgfx::Context* context) {
  if (image == nullptr) {
    return ResourceError(ResourceState::ValidEmpty, "Image reference is empty.");
  }
  if (consumer == ImageConsumer::ImagePattern) {
    auto runtime = LayerBuilder::GetNodeRuntimeImage(image);
    if (runtime != nullptr) {
      auto decoded = LayerBuilder::GetTGFXImage(runtime);
      if (decoded == nullptr) {
        return ResourceError(ResourceState::Failed, "Runtime image has no decoded pixels.");
      }
      return SnapshotImageResource(decoded, limits, context);
    }
  }
  if (image->data != nullptr) {
    if (image->data->size() > limits.maxEncodedBytes) {
      return ResourceError(ResourceState::Failed, "Image encoded byte budget exceeded.");
    }
    return DecodeOwnedImage(tgfx::Data::MakeWithCopy(image->data->bytes(), image->data->size()),
                            limits);
  }
  if (image->filePath.empty()) {
    return ResourceError(ResourceState::Missing, "Image has no supplied source.");
  }
  if (HasDataURIScheme(image->filePath)) {
    return ReadDataURIResource(image->filePath, limits);
  }
  return ReadFileResource(image->filePath, limits);
}

ResourceResult SnapshotSurfaceResource(const std::shared_ptr<tgfx::Surface>& surface,
                                       const ImageResourceLimits& limits) {
  if (surface == nullptr) {
    return ResourceError(ResourceState::Failed, "Image readback surface is unavailable.");
  }
  if (!CheckImageResourceBudget(surface->width(), surface->height(), limits, true)) {
    return ResourceError(ResourceState::Failed, "Image snapshot allocation budget exceeded.");
  }
  tgfx::Bitmap bitmap(surface->width(), surface->height(), false, false, surface->colorSpace());
  if (bitmap.isEmpty()) {
    return ResourceError(ResourceState::Failed, "Image snapshot pixel allocation failed.");
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return ResourceError(ResourceState::Failed, "Image GPU pixel readback failed.");
  }
  auto data = tgfx::ImageCodec::Encode(pixmap, tgfx::EncodedFormat::PNG, 100);
  if (data == nullptr) {
    return ResourceError(ResourceState::Failed, "Image snapshot PNG encoding failed.");
  }
  if (data->size() > limits.maxEncodedBytes) {
    return ResourceError(ResourceState::Failed, "Image snapshot PNG byte budget exceeded.");
  }
  return DecodeOwnedImage(std::move(data), limits);
}

ResourceResult SnapshotImageResource(const std::shared_ptr<tgfx::Image>& image,
                                     const ImageResourceLimits& limits, tgfx::Context* context) {
  if (image == nullptr) {
    return ResourceError(ResourceState::ValidEmpty, "Runtime image is empty.");
  }
  if (!CheckImageResourceBudget(image->width(), image->height(), limits, true)) {
    return ResourceError(ResourceState::Failed, "Runtime image snapshot budget exceeded.");
  }
  if (context == nullptr) {
    return ResourceError(ResourceState::Failed, "Runtime image snapshot needs a locked context.");
  }
  auto textureImage = image->makeTextureImage(context);
  if (textureImage == nullptr) {
    return ResourceError(ResourceState::Failed, "Runtime image context is incompatible.");
  }
  auto surface = tgfx::Surface::Make(context, image->width(), image->height(), false, 1, false, 0,
                                     image->colorSpace());
  if (surface == nullptr) {
    return ResourceError(ResourceState::Failed, "Runtime image snapshot surface creation failed.");
  }
  surface->getCanvas()->drawImage(textureImage, tgfx::SamplingOptions(tgfx::FilterMode::Nearest));
  return SnapshotSurfaceResource(surface, limits);
}

// Reads a big-endian 16-bit unsigned integer at `data`.
// Used by JPEG (segment length, SOF width/height, JFIF density) decoders.
static uint16_t ReadBE16(const uint8_t* data) {
  return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) |
                               static_cast<uint16_t>(data[1]));
}

// Reads a big-endian 32-bit unsigned integer at `data`.
// Used by PNG (chunk lengths, IHDR width/height, pHYs ppm) decoders.
static uint32_t ReadBE32(const uint8_t* data) {
  return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
         (static_cast<uint32_t>(data[2]) << 8) | static_cast<uint32_t>(data[3]);
}

bool GetPNGDimensions(const uint8_t* data, size_t size, int* width, int* height) {
  if (size < 24) {
    return false;
  }
  if (memcmp(data, PNG_SIGNATURE, 8) != 0) {
    return false;
  }
  *width = static_cast<int>(ReadBE32(data + 16));
  *height = static_cast<int>(ReadBE32(data + 20));
  return *width > 0 && *height > 0;
}

bool GetPNGDimensionsFromPath(const std::string& path, int* width, int* height) {
  if (path.rfind("data:", 0) == 0) {
    auto decoded = DecodeBase64DataURI(path);
    if (!decoded) {
      return false;
    }
    return GetPNGDimensions(decoded->bytes(), decoded->size(), width, height);
  }
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  uint8_t header[24];
  if (!file.read(reinterpret_cast<char*>(header), 24)) {
    return false;
  }
  return GetPNGDimensions(header, 24, width, height);
}

bool GetImagePNGDimensions(const Image* image, int* width, int* height) {
  if (image->data) {
    return GetPNGDimensions(image->data->bytes(), image->data->size(), width, height);
  }
  if (!image->filePath.empty()) {
    return GetPNGDimensionsFromPath(image->filePath, width, height);
  }
  return false;
}

bool GetJPEGDimensions(const uint8_t* data, size_t size, int* width, int* height) {
  if (size < 2 || data[0] != 0xFF || data[1] != 0xD8) {
    return false;
  }
  size_t offset = 2;
  while (offset + 4 < size) {
    if (data[offset] != 0xFF) {
      return false;
    }
    uint8_t marker = data[offset + 1];
    if (marker == 0xD9 || marker == 0xDA) {
      break;
    }
    auto segmentLength = static_cast<size_t>(ReadBE16(data + offset + 2)) + 2;
    // SOF0..SOF3 markers contain image dimensions.
    if (marker >= 0xC0 && marker <= 0xC3 && offset + 9 < size) {
      *height = static_cast<int>(ReadBE16(data + offset + 5));
      *width = static_cast<int>(ReadBE16(data + offset + 7));
      return *width > 0 && *height > 0;
    }
    offset += segmentLength;
  }
  return false;
}

bool GetWebPDimensions(const uint8_t* data, size_t size, int* width, int* height) {
  if (size < 16 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WEBP", 4) != 0) {
    return false;
  }
  if (size < 20) {
    return false;
  }
  const uint8_t* chunk = data + 12;
  size_t remaining = size - 12;
  if (remaining >= 18 && memcmp(chunk, "VP8 ", 4) == 0) {
    const uint8_t* vp8 = chunk + 8;
    size_t vp8Size = remaining - 8;
    if (vp8Size >= 10 && vp8[3] == 0x9D && vp8[4] == 0x01 && vp8[5] == 0x2A) {
      *width = static_cast<int>((vp8[6] | (vp8[7] << 8)) & 0x3FFF);
      *height = static_cast<int>((vp8[8] | (vp8[9] << 8)) & 0x3FFF);
      return *width > 0 && *height > 0;
    }
  } else if (remaining >= 13 && memcmp(chunk, "VP8L", 4) == 0) {
    const uint8_t* vp8l = chunk + 8;
    size_t vp8lSize = remaining - 8;
    if (vp8lSize >= 5 && vp8l[0] == 0x2F) {
      uint32_t bits = vp8l[1] | (static_cast<uint32_t>(vp8l[2]) << 8) |
                      (static_cast<uint32_t>(vp8l[3]) << 16) |
                      (static_cast<uint32_t>(vp8l[4]) << 24);
      *width = static_cast<int>((bits & 0x3FFF) + 1);
      *height = static_cast<int>(((bits >> 14) & 0x3FFF) + 1);
      return *width > 0 && *height > 0;
    }
  } else if (remaining >= 18 && memcmp(chunk, "VP8X", 4) == 0) {
    const uint8_t* vp8x = chunk + 8;
    *width = static_cast<int>((vp8x[4] | (vp8x[5] << 8) | (vp8x[6] << 16)) + 1);
    *height = static_cast<int>((vp8x[7] | (vp8x[8] << 8) | (vp8x[9] << 16)) + 1);
    return *width > 0 && *height > 0;
  }
  return false;
}

bool GetImageDimensions(const Image* image, int* width, int* height) {
  if (GetImagePNGDimensions(image, width, height)) {
    return true;
  }
  auto data = GetImageData(image);
  if (data && data->size() > 0) {
    if (GetJPEGDimensions(data->bytes(), data->size(), width, height)) {
      return true;
    }
    return GetWebPDimensions(data->bytes(), data->size(), width, height);
  }
  return false;
}

bool GetPNGDPI(const uint8_t* data, size_t size, float* dpiX, float* dpiY) {
  if (size < 8 || memcmp(data, PNG_SIGNATURE, 8) != 0) {
    return false;
  }
  size_t offset = 8;
  while (offset + 12 <= size) {
    auto chunkLen = ReadBE32(data + offset);
    if (memcmp(data + offset + 4, "pHYs", 4) == 0) {
      if (chunkLen == 9 && offset + 8 + 9 <= size) {
        const uint8_t* d = data + offset + 8;
        auto ppuX = ReadBE32(d);
        auto ppuY = ReadBE32(d + 4);
        uint8_t unit = d[8];
        if (unit == 1 && ppuX > 0 && ppuY > 0) {
          *dpiX = static_cast<float>(ppuX) * 0.0254f;
          *dpiY = static_cast<float>(ppuY) * 0.0254f;
          return true;
        }
      }
      return false;
    }
    if (memcmp(data + offset + 4, "IDAT", 4) == 0) {
      break;
    }
    // Use size_t addition to avoid uint32_t wrap-around that could freeze the
    // loop on a malformed PNG with chunkLen near 0xFFFFFFF4.
    offset += 12 + static_cast<size_t>(chunkLen);
  }
  return false;
}

bool GetJPEGDPI(const uint8_t* data, size_t size, float* dpiX, float* dpiY) {
  if (size < 2 || data[0] != 0xFF || data[1] != 0xD8) {
    return false;
  }
  size_t offset = 2;
  while (offset + 4 < size) {
    if (data[offset] != 0xFF) {
      return false;
    }
    uint8_t marker = data[offset + 1];
    if (marker == 0xD9 || marker == 0xDA) {
      break;
    }
    auto segLen = ReadBE16(data + offset + 2);
    if (marker == 0xE0 && segLen >= 16 && offset + 2 + segLen <= size) {
      if (memcmp(data + offset + 4, "JFIF\0", 5) == 0) {
        uint8_t units = data[offset + 11];
        auto xDensity = ReadBE16(data + offset + 12);
        auto yDensity = ReadBE16(data + offset + 14);
        if (xDensity > 0 && yDensity > 0) {
          if (units == 1) {
            *dpiX = static_cast<float>(xDensity);
            *dpiY = static_cast<float>(yDensity);
            return true;
          } else if (units == 2) {
            *dpiX = static_cast<float>(xDensity) * 2.54f;
            *dpiY = static_cast<float>(yDensity) * 2.54f;
            return true;
          }
        }
      }
    }
    offset += 2 + segLen;
  }
  return false;
}

bool GetImageDPI(const Image* image, float* dpiX, float* dpiY) {
  auto data = GetImageData(image);
  if (!data || data->size() == 0) {
    return false;
  }
  if (GetPNGDPI(data->bytes(), data->size(), dpiX, dpiY)) {
    return true;
  }
  return GetJPEGDPI(data->bytes(), data->size(), dpiX, dpiY);
}

bool IsJPEG(const uint8_t* data, size_t size) {
  return size >= 2 && data[0] == 0xFF && data[1] == 0xD8;
}

bool IsWebP(const uint8_t* data, size_t size) {
  return size >= 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0;
}

std::shared_ptr<tgfx::Data> ConvertWebPToPNG(const std::shared_ptr<tgfx::Data>& webpData) {
  if (!webpData) {
    return nullptr;
  }
  auto codec = tgfx::ImageCodec::MakeFrom(webpData);
  if (!codec) {
    return nullptr;
  }
  tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false);
  if (bitmap.isEmpty()) {
    return nullptr;
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return nullptr;
  }
  return tgfx::ImageCodec::Encode(pixmap, tgfx::EncodedFormat::PNG, 100);
}

std::shared_ptr<tgfx::Data> GetImageData(const Image* image) {
  if (image == nullptr) {
    return nullptr;
  }
  if (image->data) {
    return tgfx::Data::MakeWithCopy(image->data->bytes(), image->data->size());
  }
  if (HasDataURIScheme(image->filePath)) {
    auto decoded = DecodeBase64DataURI(image->filePath);
    if (decoded == nullptr) {
      return nullptr;
    }
    return tgfx::Data::MakeWithCopy(decoded->bytes(), decoded->size());
  }
  if (!image->filePath.empty() && image->filePath.find("://") == std::string::npos) {
    return tgfx::Data::MakeFromFile(image->filePath);
  }
  return nullptr;
}

}  // namespace pagx
