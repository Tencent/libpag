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
#include <string_view>
#include <unordered_map>
#include <vector>
#include "pagx/nodes/Image.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageMime.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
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

class OwnedPixelCodec : public tgfx::ImageCodec {
 public:
  OwnedPixelCodec(std::shared_ptr<tgfx::ImageCodec> pixels, std::shared_ptr<tgfx::Data> encoded,
                  tgfx::Orientation orientation)
      : ImageCodec(pixels->width(), pixels->height(), orientation, pixels->colorSpace()),
        pixels(std::move(pixels)), encoded(std::move(encoded)) {
  }

 protected:
  bool onReadPixels(tgfx::ColorType colorType, tgfx::AlphaType alphaType, size_t rowBytes,
                    std::shared_ptr<tgfx::ColorSpace> colorSpace,
                    void* destination) const override {
    auto info = tgfx::ImageInfo::Make(width(), height(), colorType, alphaType, rowBytes,
                                      std::move(colorSpace));
    return pixels->readPixels(info, destination);
  }

  std::shared_ptr<tgfx::Data> getEncodedData() const override {
    return encoded;
  }

 private:
  std::shared_ptr<tgfx::ImageCodec> pixels = nullptr;
  std::shared_ptr<tgfx::Data> encoded = nullptr;
};

static void ReleaseBitmapPixels(const void*, void* context) {
  delete static_cast<std::shared_ptr<tgfx::Bitmap>*>(context);
}

static std::shared_ptr<tgfx::ImageCodec> MakeOwnedPixelCodec(
    std::shared_ptr<tgfx::Bitmap> bitmap, const std::shared_ptr<tgfx::Data>& encoded,
    tgfx::Orientation orientation) {
  auto* pixels = bitmap->lockPixels();
  if (pixels == nullptr) {
    return nullptr;
  }
  auto* owner = new std::shared_ptr<tgfx::Bitmap>(bitmap);
  auto data =
      tgfx::Data::MakeAdopted(pixels, bitmap->info().byteSize(), ReleaseBitmapPixels, owner);
  bitmap->unlockPixels();
  if (data == nullptr) {
    delete owner;
    return nullptr;
  }
  auto codec = tgfx::ImageCodec::MakeFrom(bitmap->info(), data);
  return codec != nullptr ? std::make_shared<OwnedPixelCodec>(codec, encoded, orientation)
                          : nullptr;
}

static ResourceResult MakeReadyImageResource(std::shared_ptr<tgfx::Data> data,
                                             std::shared_ptr<tgfx::Bitmap> bitmap,
                                             tgfx::Orientation orientation,
                                             const std::shared_ptr<AllocationReservation>& storage,
                                             const char* mime) {
  auto decoded = tgfx::Image::MakeFrom(*bitmap);
  if (decoded != nullptr) {
    decoded = decoded->makeOriented(orientation);
  }
  auto codec = MakeOwnedPixelCodec(bitmap, data, orientation);
  if (decoded == nullptr || codec == nullptr) {
    return ResourceError(ResourceState::Failed, "Decoded image ownership failed.");
  }
  ResourceResult result = {};
  result.state = ResourceState::Ready;
  result.encodedData = std::move(data);
  result.mimeType = mime;
  result.decodedImage = RetainAllocation(std::move(decoded), storage);
  result.actualImage = result.decodedImage;
  result.decodedCodec = std::move(codec);
  result.width = result.decodedImage->width();
  result.height = result.decodedImage->height();
  // Consumers decode the encoded bytes, and an ICC round-trip may not hash equal to the in-memory
  // bitmap's parametric space, so report the color space those bytes actually carry.
  result.colorSpace = result.decodedImage->colorSpace();
  auto encodedCodec = tgfx::ImageCodec::MakeFrom(result.encodedData);
  if (encodedCodec != nullptr && encodedCodec->colorSpace() != nullptr) {
    result.colorSpace = encodedCodec->colorSpace();
  }
  result.sourceIdentity = ImageSourceIdentity(result.encodedData);
  return result;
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
  if (codec->width() <= 0 || codec->height() <= 0) {
    return ResourceError(ResourceState::Invalid, "Image codec dimensions are invalid.");
  }
  if (!CheckImageResourceBudget(codec->width(), codec->height(), limits, false)) {
    return ResourceError(ResourceState::Failed, "Image decoded pixel budget exceeded.");
  }
  auto budget = GetAllocationBudget();
  size_t pixelCount = 0;
  size_t bytes = 0;
  AllocationReservation pixels(budget, AllocationKind::Pixels);
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  if (!CheckedAllocationSize(static_cast<size_t>(codec->width()),
                             static_cast<size_t>(codec->height()), &pixelCount) ||
      !CheckedAllocationSize(pixelCount, 4, &bytes) || !pixels.resize(pixelCount) ||
      !storage->resize(bytes)) {
    return ResourceError(ResourceState::Failed, "Image decoded storage budget exceeded.");
  }
  auto bitmap = std::make_shared<tgfx::Bitmap>(codec->width(), codec->height(), false, false,
                                               codec->colorSpace());
  if (bitmap->isEmpty()) {
    return ResourceError(ResourceState::Failed, "Image pixel allocation failed.");
  }
  pixels.commit();
  bitmap = RetainAllocation(std::move(bitmap), storage);
  {
    // The Pixmap keeps the pixel lock alive; release it before adopting the bitmap as an owned
    // codec, which locks the same pixels again.
    tgfx::Pixmap pixmap(*bitmap);
    if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
      return ResourceError(ResourceState::Invalid, "Image pixel decoding failed.");
    }
  }
  return MakeReadyImageResource(std::move(data), std::move(bitmap), codec->orientation(), storage,
                                mime);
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
    return ResourceError(
        GetAllocationBudget()->failed() ? ResourceState::Failed : ResourceState::Invalid,
        "Image data URI decoding failed.");
  }
  return DecodeOwnedImage(ToTGFXData(data), limits);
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
  auto budget = GetAllocationBudget();
  AllocationReservation encoded(budget, AllocationKind::EncodedBytes);
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  if (!encoded.resize(size) || !storage->resize(size)) {
    return ResourceError(ResourceState::Failed, "Image file storage budget exceeded.");
  }
  std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[size]);
  if (bytes == nullptr) {
    return ResourceError(ResourceState::Failed, "Image file byte allocation failed.");
  }
  encoded.commit();
  stream.seekg(0);
  if (!stream.read(reinterpret_cast<char*>(bytes.get()), static_cast<std::streamsize>(size))) {
    return ResourceError(ResourceState::Failed, "Image file reading failed.");
  }
  auto data = RetainAllocation(tgfx::Data::MakeAdopted(bytes.release(), size), std::move(storage));
  return DecodeOwnedImage(std::move(data), limits);
}

static ResourceResult SnapshotImageResourceUncached(const std::shared_ptr<tgfx::Image>& image,
                                                    const ImageResourceLimits& limits,
                                                    tgfx::Context* context);

// Authored bytes can be replaced on the Image node at any time, so the resolved resource keeps an
// independent copy instead of aliasing the live node buffer.
static ResourceResult DecodeAuthoredImageData(const std::shared_ptr<Data>& source,
                                              const ImageResourceLimits& limits) {
  if (source == nullptr || source->size() == 0) {
    return DecodeOwnedImage(ToTGFXData(source), limits);
  }
  auto copy = Data::MakeWithCopy(source->data(), source->size());
  if (copy == nullptr) {
    return ResourceError(ResourceState::Failed, "Image encoded byte allocation failed.");
  }
  return DecodeOwnedImage(ToTGFXData(copy), limits);
}

// Keeps the authored encoded stream as-is when an output consumer only needs the bytes. A runtime
// image may be a texture-backed rendering cache that requires a locked context to reproduce, so
// preferring the authored payload here lets SVG embeds keep the original encoding and MIME without
// decoding, re-encoding or depending on that runtime texture.
static ResourceResult MakeEncodedAuthoredImageData(const std::shared_ptr<Data>& source,
                                                   const ImageResourceLimits& limits) {
  if (source == nullptr || source->size() == 0) {
    return DecodeOwnedImage(ToTGFXData(source), limits);
  }
  if (source->size() > limits.maxEncodedBytes) {
    return ResourceError(ResourceState::Failed, "Image encoded byte budget exceeded.");
  }
  auto copy = Data::MakeWithCopy(source->data(), source->size());
  if (copy == nullptr) {
    return ResourceError(ResourceState::Failed, "Image encoded byte allocation failed.");
  }
  auto data = ToTGFXData(copy);
  auto mime = DetectImageMime(data->bytes(), data->size());
  if (mime == nullptr || !IsCompleteImageStream(data, mime)) {
    return ResourceError(ResourceState::Invalid,
                         "Image encoded stream is incomplete or unrecognized.");
  }
  auto image = tgfx::Image::MakeFromEncoded(data);
  if (image == nullptr || image->width() <= 0 || image->height() <= 0) {
    return ResourceError(ResourceState::Invalid, "Image codec rejected the encoded stream.");
  }
  if (!CheckImageResourceBudget(image->width(), image->height(), limits, false)) {
    return ResourceError(ResourceState::Failed, "Image decoded pixel budget exceeded.");
  }
  ResourceResult result = {};
  result.state = ResourceState::Ready;
  result.encodedData = std::move(data);
  result.mimeType = mime;
  result.width = image->width();
  result.height = image->height();
  result.colorSpace = image->colorSpace();
  result.sourceIdentity = ImageSourceIdentity(result.encodedData);
  return result;
}

static ResourceResult ResolveImageResourceUncached(const Image* image, ImageConsumer consumer,
                                                   const ImageResourceLimits& limits,
                                                   tgfx::Context* context) {
  if (image == nullptr) {
    return ResourceError(ResourceState::ValidEmpty, "Image reference is empty.");
  }
  if (consumer == ImageConsumer::ImagePattern) {
    // Authored bytes stay authoritative even when the runtime wrapper owns GPU pixels: the embed
    // only needs the original encoded stream and must not depend on a locked context. A context is
    // passed by non-embed consumers (for example a tiled PPT pattern) that also need decoded
    // pixels, so those keep the decoded view of the same authored bytes.
    auto runtime = LayerBuilder::GetNodeRuntimeImage(image);
    if (image->data != nullptr) {
      if (runtime != nullptr && context == nullptr) {
        return MakeEncodedAuthoredImageData(image->data, limits);
      }
      if (image->data->size() > limits.maxEncodedBytes) {
        return ResourceError(ResourceState::Failed, "Image encoded byte budget exceeded.");
      }
      return DecodeAuthoredImageData(image->data, limits);
    }
    if (runtime != nullptr) {
      auto decoded = LayerBuilder::GetTGFXImage(runtime);
      if (decoded == nullptr) {
        return ResourceError(ResourceState::Failed, "Runtime image has no decoded pixels.");
      }
      return SnapshotImageResourceUncached(decoded, limits, context);
    }
  }
  if (image->data != nullptr) {
    if (image->data->size() > limits.maxEncodedBytes) {
      return ResourceError(ResourceState::Failed, "Image encoded byte budget exceeded.");
    }
    return DecodeAuthoredImageData(image->data, limits);
  }
  if (image->filePath.empty()) {
    return ResourceError(ResourceState::Missing, "Image has no supplied source.");
  }
  if (HasDataURIScheme(image->filePath)) {
    return ReadDataURIResource(image->filePath, limits);
  }
  return ReadFileResource(image->filePath, limits);
}

template <typename PixelSource>
static ResourceResult EncodeReadableImageAsPNG(PixelSource& source,
                                               const ImageResourceLimits& limits,
                                               const char* readError) {
  if (!CheckImageResourceBudget(source.width(), source.height(), limits, true)) {
    return ResourceError(ResourceState::Failed, "Image snapshot allocation budget exceeded.");
  }
  auto budget = GetAllocationBudget();
  size_t pixelCount = 0;
  size_t bytes = 0;
  size_t encodedBound = 0;
  AllocationReservation pixels(budget, AllocationKind::Pixels);
  AllocationReservation encoded(budget, AllocationKind::EncodedBytes);
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  auto outputStorage =
      std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  if (!CheckedAllocationSize(static_cast<size_t>(source.width()),
                             static_cast<size_t>(source.height()), &pixelCount) ||
      !CheckedAllocationSize(pixelCount, 4, &bytes) ||
      !GetImagePNGEncodingBound(source.width(), source.height(), &encodedBound) ||
      !pixels.resize(pixelCount) || !encoded.resize(encodedBound) || !storage->resize(bytes) ||
      !outputStorage->resize(encodedBound)) {
    return ResourceError(ResourceState::Failed, "Image snapshot storage budget exceeded.");
  }
  auto bitmap = std::make_shared<tgfx::Bitmap>(source.width(), source.height(), false, false,
                                               source.colorSpace());
  if (bitmap->isEmpty()) {
    return ResourceError(ResourceState::Failed, "Image snapshot pixel allocation failed.");
  }
  pixels.commit();
  bitmap = RetainAllocation(std::move(bitmap), storage);
  std::shared_ptr<tgfx::Data> data = {};
  {
    // Release the Pixmap's pixel lock before MakeReadyImageResource adopts the bitmap.
    tgfx::Pixmap pixmap(*bitmap);
    auto* writablePixels = pixmap.writablePixels();
    if (writablePixels == nullptr || !source.readPixels(pixmap.info(), writablePixels)) {
      return ResourceError(ResourceState::Failed, readError);
    }
    data = tgfx::ImageCodec::Encode(pixmap, tgfx::EncodedFormat::PNG, 100);
  }
  if (data == nullptr || data->size() > encodedBound ||
      !IsCompletePNG(data->bytes(), data->size())) {
    return ResourceError(ResourceState::Failed, "Image snapshot PNG encoding failed.");
  }
  if (!encoded.resize(data->size()) || !outputStorage->resize(data->size())) {
    return ResourceError(ResourceState::Failed, "Image snapshot PNG byte budget exceeded.");
  }
  encoded.commit();
  data = RetainAllocation(std::move(data), std::move(outputStorage));
  return MakeReadyImageResource(std::move(data), std::move(bitmap), tgfx::Orientation::TopLeft,
                                storage, "image/png");
}

static ResourceResult SnapshotSurfaceResourceUncached(const std::shared_ptr<tgfx::Surface>& surface,
                                                      const ImageResourceLimits& limits) {
  if (surface == nullptr) {
    return ResourceError(ResourceState::Failed, "Image readback surface is unavailable.");
  }
  return EncodeReadableImageAsPNG(*surface, limits, "Image GPU pixel readback failed.");
}

ResourceResult EncodeImageCodecAsPNG(const tgfx::ImageCodec& codec,
                                     const ImageResourceLimits& limits) {
  if (codec.orientation() != tgfx::Orientation::TopLeft) {
    return ResourceError(ResourceState::Failed, "CPU image encoding requires top-left pixels.");
  }
  return EncodeReadableImageAsPNG(codec, limits, "Image codec pixel decoding failed.");
}

static ResourceResult SnapshotImageResourceUncached(const std::shared_ptr<tgfx::Image>& image,
                                                    const ImageResourceLimits& limits,
                                                    tgfx::Context* context) {
  if (image == nullptr) {
    return ResourceError(ResourceState::ValidEmpty, "Runtime image is empty.");
  }
  if (!CheckImageResourceBudget(image->width(), image->height(), limits, true)) {
    return ResourceError(ResourceState::Failed, "Runtime image snapshot budget exceeded.");
  }
  if (context == nullptr) {
    return ResourceError(ResourceState::Failed, "Runtime image snapshot needs a locked context.");
  }
  auto budget = GetAllocationBudget();
  size_t pixelCount = 0;
  AllocationReservation upload(budget, AllocationKind::Pixels);
  AllocationReservation pixels(budget, AllocationKind::Pixels);
  if (!CheckedAllocationSize(static_cast<size_t>(image->width()),
                             static_cast<size_t>(image->height()), &pixelCount) ||
      (!image->isTextureBacked() && !upload.resize(pixelCount)) || !pixels.resize(pixelCount)) {
    return ResourceError(ResourceState::Failed, "Runtime image surface budget exceeded.");
  }
  auto textureImage = image->makeTextureImage(context);
  if (textureImage == nullptr) {
    return ResourceError(ResourceState::Failed, "Runtime image context is incompatible.");
  }
  if (!image->isTextureBacked() && textureImage != image) {
    upload.commit();
  }
  auto surface = tgfx::Surface::Make(context, image->width(), image->height(), false, 1, false, 0,
                                     image->colorSpace());
  if (surface == nullptr) {
    return ResourceError(ResourceState::Failed, "Runtime image snapshot surface creation failed.");
  }
  pixels.commit();
  surface->getCanvas()->drawImage(textureImage, tgfx::SamplingOptions(tgfx::FilterMode::Nearest));
  auto result = SnapshotSurfaceResourceUncached(surface, limits);
  if (result.state == ResourceState::Ready) {
    result.actualImage = image;
  }
  return result;
}

struct ImageCacheKey {
  ResourceSourceKind kind = ResourceSourceKind::Empty;
  ImageConsumer consumer = ImageConsumer::ImagePattern;
  const void* identity = nullptr;
  const void* context = nullptr;
  const PAGXDocument* owner = nullptr;
  uint64_t generation = 0;
  std::string_view locator = {};
  // Separates the encoded-only authored view from its decoded view, so a bake consumer never
  // receives bytes-only pixels and an embed consumer never pays for a decode it does not need.
  bool encodedOnly = false;

  bool operator==(const ImageCacheKey& other) const {
    return kind == other.kind && consumer == other.consumer && identity == other.identity &&
           context == other.context && owner == other.owner && generation == other.generation &&
           locator == other.locator && encodedOnly == other.encodedOnly;
  }
};

struct ImageCacheKeyHash {
  size_t operator()(const ImageCacheKey& key) const {
    auto hash = std::hash<const void*>{}(key.identity);
    hash ^= std::hash<const void*>{}(key.context) << 1;
    hash ^= std::hash<const void*>{}(key.owner) << 2;
    hash ^= std::hash<std::string_view>{}(key.locator) << 3;
    hash ^= std::hash<uint64_t>{}(key.generation) << 4;
    hash ^= static_cast<size_t>(key.kind) << 5;
    hash ^= static_cast<size_t>(key.consumer) << 6;
    hash ^= static_cast<size_t>(key.encodedOnly) << 7;
    return hash;
  }
};

struct CachedImageResource {
  std::shared_ptr<const ResourceResult> result = nullptr;
  std::shared_ptr<const void> source = nullptr;
  std::shared_ptr<const std::string> locator = nullptr;
  std::shared_ptr<AllocationReservation> storage = nullptr;
};

struct CachedImageURI {
  std::shared_ptr<const ResourceResult> resource = nullptr;
  std::shared_ptr<const std::string> value = nullptr;
};

struct ImageResourceCache::Impl {
  explicit Impl(std::shared_ptr<AllocationBudget> budget) : budget(std::move(budget)) {
    if (this->budget == nullptr) {
      this->budget = GetAllocationBudget();
    }
  }

  std::shared_ptr<const ResourceResult> record(std::shared_ptr<const ResourceResult> result) {
    if (firstFailure == nullptr && result->state != ResourceState::Ready &&
        result->state != ResourceState::ValidEmpty) {
      firstFailure = result;
    }
    return result;
  }

  std::shared_ptr<AllocationReservation> reserveEntry(const ImageCacheKey& key) {
    constexpr size_t ENTRY_BYTES = sizeof(ImageCacheKey) + sizeof(CachedImageResource) + 256;
    if (key.locator.size() > std::numeric_limits<size_t>::max() - ENTRY_BYTES - 1 ||
        !CheckAllocationCount(budget, AllocationKind::GeneratedElements, 1)) {
      budget->reject("image resource cache allocation size overflow");
      return nullptr;
    }
    auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
    return storage->resize(ENTRY_BYTES + key.locator.size() + 1) ? storage : nullptr;
  }

  std::shared_ptr<const ResourceResult> store(ImageCacheKey key, std::shared_ptr<const void> source,
                                              ResourceResult result,
                                              std::shared_ptr<AllocationReservation> storage) {
    AllocationReservation element(budget, AllocationKind::GeneratedElements);
    if (!element.resize(1)) {
      return std::make_shared<ResourceResult>(
          ResourceError(ResourceState::Failed, "Image cache entry budget exceeded."));
    }
    result.sourceKind = key.kind;
    result.actualSourceIdentity = key.identity;
    result.ownerDocument = key.owner;
    result.generation = key.generation;
    CachedImageResource entry = {};
    entry.result = std::make_shared<ResourceResult>(std::move(result));
    entry.source = std::move(source);
    if (!key.locator.empty()) {
      entry.locator = std::make_shared<const std::string>(key.locator);
      key.locator = *entry.locator;
    }
    entry.storage = std::move(storage);
    auto inserted = resources.emplace(std::move(key), std::move(entry));
    element.commit();
    return record(inserted.first->second.result);
  }

  std::shared_ptr<AllocationBudget> budget = nullptr;
  std::unordered_map<ImageCacheKey, CachedImageResource, ImageCacheKeyHash> resources = {};
  std::unordered_map<const ResourceResult*, CachedImageURI> uris = {};
  std::shared_ptr<const ResourceResult> firstFailure = nullptr;
};

static std::shared_ptr<const ResourceResult> ResourceLimitResult(
    const std::shared_ptr<const ResourceResult>& resource, const ImageResourceLimits& limits) {
  if (resource->state == ResourceState::Ready &&
      (resource->encodedData == nullptr || resource->encodedData->size() > limits.maxEncodedBytes ||
       !CheckImageResourceBudget(resource->width, resource->height, limits, false))) {
    auto result = std::make_shared<ResourceResult>(*resource);
    result->state = ResourceState::Failed;
    result->reason = "Cached image exceeds the consumer allocation limits.";
    return result;
  }
  return resource;
}

ImageResourceCache::ImageResourceCache(std::shared_ptr<AllocationBudget> budget)
    : impl(std::make_unique<Impl>(std::move(budget))) {
}

ImageResourceCache::~ImageResourceCache() = default;

const std::shared_ptr<AllocationBudget>& ImageResourceCache::allocationBudget() const {
  return impl->budget;
}

std::shared_ptr<const ResourceResult> ImageResourceCache::firstFailure() const {
  return impl->firstFailure;
}

std::shared_ptr<const ResourceResult> ImageResourceCache::resolve(
    const Image* image, ImageConsumer consumer, const ImageResourceLimits& limits,
    tgfx::Context* context, const PAGXDocument* ownerDocument, uint64_t generation) {
  ScopedAllocationBudget allocationScope(impl->budget);
  ImageCacheKey key = {};
  key.consumer = consumer;
  key.owner = ownerDocument;
  key.generation = generation;
  std::shared_ptr<const void> source = nullptr;
  auto runtime = consumer == ImageConsumer::ImagePattern && image != nullptr
                     ? LayerBuilder::GetNodeRuntimeImage(image)
                     : nullptr;
  auto actual = LayerBuilder::GetTGFXImage(runtime);
  // Authored bytes already carry the exact encoded stream an SVG embed needs and never require a
  // locked context, so an image pattern selects them before any runtime wrapper, including a
  // texture-backed one. Consumers without authored bytes still resolve their runtime image below.
  const bool preferAuthoredBytes = image != nullptr && image->data != nullptr;
  if (runtime != nullptr && !preferAuthoredBytes) {
    key.kind = ResourceSourceKind::RuntimeImage;
    key.identity = actual != nullptr ? static_cast<const void*>(actual.get()) : runtime.get();
    key.context = context;
    source = actual != nullptr ? std::shared_ptr<const void>(actual) : runtime;
    if (actual == nullptr || context == nullptr ||
        !CheckImageResourceBudget(actual->width(), actual->height(), limits, true) ||
        (actual->isTextureBacked() && actual->makeTextureImage(context) == nullptr)) {
      auto found = impl->resources.find(key);
      if (found != impl->resources.end() && found->second.result->state == ResourceState::Failed) {
        return found->second.result;
      }
      auto failure = ResourceError(ResourceState::Failed, "Runtime image context is incompatible.");
      failure.sourceImage = image;
      if (found != impl->resources.end()) {
        return impl->record(std::make_shared<ResourceResult>(std::move(failure)));
      }
      auto storage = impl->reserveEntry(key);
      if (storage == nullptr) {
        return std::make_shared<ResourceResult>(
            ResourceError(ResourceState::Failed, "Image cache storage budget exceeded."));
      }
      return impl->store(std::move(key), std::move(source), std::move(failure), std::move(storage));
    }
  } else if (image != nullptr && image->data != nullptr) {
    key.kind = ResourceSourceKind::AuthoredData;
    key.identity = image->data.get();
    key.generation = 0;
    key.encodedOnly = runtime != nullptr && context == nullptr;
    source = image->data;
  } else if (image != nullptr && !image->filePath.empty()) {
    key.kind =
        HasDataURIScheme(image->filePath) ? ResourceSourceKind::DataURI : ResourceSourceKind::File;
    key.locator = image->filePath;
    if (key.kind == ResourceSourceKind::DataURI) {
      key.generation = 0;
    }
  } else {
    key.identity = image;
  }
  auto found = impl->resources.find(key);
  if (found != impl->resources.end()) {
    return impl->record(ResourceLimitResult(found->second.result, limits));
  }
  auto storage = impl->reserveEntry(key);
  if (storage == nullptr) {
    return std::make_shared<ResourceResult>(
        ResourceError(ResourceState::Failed, "Image cache storage budget exceeded."));
  }
  auto result = ResolveImageResourceUncached(image, consumer, limits, context);
  result.sourceImage = image;
  return impl->store(std::move(key), std::move(source), std::move(result), std::move(storage));
}

std::shared_ptr<const ResourceResult> ImageResourceCache::snapshot(
    const std::shared_ptr<tgfx::Image>& image, const ImageResourceLimits& limits,
    tgfx::Context* context, uint64_t generation) {
  ScopedAllocationBudget allocationScope(impl->budget);
  ImageCacheKey key = {};
  key.kind = ResourceSourceKind::SnapshotImage;
  key.identity = image.get();
  key.context = context;
  key.generation = generation;
  if (image != nullptr &&
      (context == nullptr ||
       !CheckImageResourceBudget(image->width(), image->height(), limits, true) ||
       (image->isTextureBacked() && image->makeTextureImage(context) == nullptr))) {
    auto found = impl->resources.find(key);
    if (found != impl->resources.end() && found->second.result->state == ResourceState::Failed) {
      return found->second.result;
    }
    auto failure = ResourceError(ResourceState::Failed, "Image snapshot context is incompatible.");
    if (found != impl->resources.end()) {
      return impl->record(std::make_shared<ResourceResult>(std::move(failure)));
    }
    auto storage = impl->reserveEntry(key);
    if (storage == nullptr) {
      return impl->record(std::make_shared<ResourceResult>(std::move(failure)));
    }
    return impl->store(std::move(key), image, std::move(failure), std::move(storage));
  }
  auto found = impl->resources.find(key);
  if (found != impl->resources.end()) {
    return impl->record(ResourceLimitResult(found->second.result, limits));
  }
  auto storage = impl->reserveEntry(key);
  if (storage == nullptr) {
    return std::make_shared<ResourceResult>(
        ResourceError(ResourceState::Failed, "Image cache storage budget exceeded."));
  }
  auto result = SnapshotImageResourceUncached(image, limits, context);
  return impl->store(std::move(key), image, std::move(result), std::move(storage));
}

std::shared_ptr<const ResourceResult> ImageResourceCache::snapshotSurface(
    const std::shared_ptr<tgfx::Surface>& surface, const ImageResourceLimits& limits,
    uint64_t generation) {
  ScopedAllocationBudget allocationScope(impl->budget);
  ImageCacheKey key = {};
  key.kind = ResourceSourceKind::SnapshotSurface;
  key.identity = surface.get();
  key.generation = generation;
  auto found = impl->resources.find(key);
  if (found != impl->resources.end()) {
    return impl->record(ResourceLimitResult(found->second.result, limits));
  }
  auto storage = impl->reserveEntry(key);
  if (storage == nullptr) {
    return std::make_shared<ResourceResult>(
        ResourceError(ResourceState::Failed, "Image cache storage budget exceeded."));
  }
  auto result = SnapshotSurfaceResourceUncached(surface, limits);
  return impl->store(std::move(key), surface, std::move(result), std::move(storage));
}

std::shared_ptr<const std::string> ImageResourceCache::dataURI(
    const std::shared_ptr<const ResourceResult>& resource) {
  ScopedAllocationBudget allocationScope(impl->budget);
  if (resource == nullptr || resource->state != ResourceState::Ready ||
      resource->encodedData == nullptr || resource->mimeType.empty()) {
    return nullptr;
  }
  auto found = impl->uris.find(resource.get());
  if (found != impl->uris.end()) {
    return found->second.value;
  }
  size_t groups = resource->encodedData->size() / 3 + (resource->encodedData->size() % 3 != 0);
  size_t encodedLength = 0;
  if (!CheckedAllocationSize(groups, 4, &encodedLength) ||
      resource->mimeType.size() > std::numeric_limits<size_t>::max() - 14 ||
      encodedLength > std::numeric_limits<size_t>::max() - resource->mimeType.size() - 14) {
    impl->budget->reject("image data URI allocation size overflow");
    return nullptr;
  }
  size_t prefixLength = resource->mimeType.size() + 13;
  auto storage =
      std::make_shared<AllocationReservation>(impl->budget, AllocationKind::WorkingBytes);
  AllocationReservation prefix(impl->budget, AllocationKind::OutputBytes);
  AllocationReservation entry(impl->budget, AllocationKind::GeneratedElements);
  if (!storage->resize(encodedLength + prefixLength + 1) || !prefix.resize(prefixLength) ||
      !entry.resize(1)) {
    return nullptr;
  }
  auto encoded = Base64Encode(resource->encodedData->bytes(), resource->encodedData->size());
  if (impl->budget->failed()) {
    return nullptr;
  }
  AllocationReservation growingStorage(impl->budget, AllocationKind::WorkingBytes);
  if (encoded.capacity() == std::numeric_limits<size_t>::max() ||
      !growingStorage.resize(encoded.capacity() + 1)) {
    return nullptr;
  }
  encoded.reserve(encodedLength + prefixLength);
  encoded.insert(0, "data:" + resource->mimeType + ";base64,");
  auto value = std::make_shared<const std::string>(std::move(encoded));
  value = RetainAllocation(std::move(value), std::move(storage));
  CachedImageURI cached = {};
  cached.resource = resource;
  cached.value = value;
  impl->uris.emplace(resource.get(), std::move(cached));
  prefix.commit();
  entry.commit();
  return value;
}

ResourceResult ResolveImageResource(const Image* image, ImageConsumer consumer,
                                    const ImageResourceLimits& limits, tgfx::Context* context) {
  auto cache = ScopedImageResourceCache::Current();
  if (cache != nullptr) {
    return *cache->resolve(image, consumer, limits, context);
  }
  ScopedAllocationBudget allocationScope(GetAllocationBudget());
  return ResolveImageResourceUncached(image, consumer, limits, context);
}

ResourceResult SnapshotImageResource(const std::shared_ptr<tgfx::Image>& image,
                                     const ImageResourceLimits& limits, tgfx::Context* context) {
  auto cache = ScopedImageResourceCache::Current();
  if (cache != nullptr) {
    return *cache->snapshot(image, limits, context);
  }
  ScopedAllocationBudget allocationScope(GetAllocationBudget());
  return SnapshotImageResourceUncached(image, limits, context);
}

ResourceResult SnapshotSurfaceResource(const std::shared_ptr<tgfx::Surface>& surface,
                                       const ImageResourceLimits& limits) {
  ScopedAllocationBudget allocationScope(GetAllocationBudget());
  return SnapshotSurfaceResourceUncached(surface, limits);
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
  if (IsDataUri(path)) {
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
