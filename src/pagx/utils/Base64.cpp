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

#include "Base64.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <memory>
#include <new>
#include "pagx/utils/AllocationBudget.h"
#include "pagx/utils/StringUtils.h"

namespace pagx {

static std::shared_ptr<Data> DecodeBase64Range(std::string_view encodedString, size_t inputOffset,
                                               size_t inputLength, size_t maxOutputBytes) {
  static const std::array<unsigned char, 128> decodingTable = {
      64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
      64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 62,
      64, 64, 64, 63, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 64, 64, 64, 64, 64, 64, 64, 0,
      1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
      23, 24, 25, 64, 64, 64, 64, 64, 64, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38,
      39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 64, 64, 64, 64, 64};

  if (inputOffset > encodedString.size() || inputLength > encodedString.size() - inputOffset ||
      inputLength % 4 != 0 || inputLength / 4 > std::numeric_limits<size_t>::max() / 3) {
    return nullptr;
  }
  auto inputEnd = inputOffset + inputLength;
  size_t outputLength = inputLength / 4 * 3;
  if (inputLength >= 1 && encodedString[inputEnd - 1] == '=') {
    --outputLength;
  }
  if (inputLength >= 2 && encodedString[inputEnd - 2] == '=') {
    --outputLength;
  }
  outputLength = std::min(outputLength, maxOutputBytes);
  auto budget = GetAllocationBudget();
  AllocationReservation encoded(budget, AllocationKind::EncodedBytes);
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  if (!encoded.resize(outputLength) || !storage->resize(outputLength)) {
    return nullptr;
  }
  std::unique_ptr<uint8_t[]> output(new (std::nothrow) uint8_t[outputLength]);
  if (output == nullptr) {
    budget->reject("base64 decoded storage allocation failed");
    return nullptr;
  }
  encoded.commit();
  for (size_t i = inputOffset, j = 0; i < inputEnd;) {
    auto ch0 = static_cast<unsigned char>(encodedString[i]);
    auto ch1 = static_cast<unsigned char>(encodedString[i + 1]);
    auto ch2 = static_cast<unsigned char>(encodedString[i + 2]);
    auto ch3 = static_cast<unsigned char>(encodedString[i + 3]);
    auto a = ch0 < 128 ? decodingTable[ch0] : 64;
    auto b = ch1 < 128 ? decodingTable[ch1] : 64;
    auto c = ch2 < 128 ? decodingTable[ch2] : 64;
    auto d = ch3 < 128 ? decodingTable[ch3] : 64;
    i += 4;
    // The first two characters must always be valid Base64 characters.
    if (a >= 64 || b >= 64) {
      return nullptr;
    }
    // The third character can only be invalid (64) if it is a padding '='.
    if (c >= 64 && encodedString[i - 2] != '=') {
      return nullptr;
    }
    // The fourth character can only be invalid (64) if it is a padding '='.
    if (d >= 64 && encodedString[i - 1] != '=') {
      return nullptr;
    }
    if ((c >= 64 || d >= 64) && i != inputEnd) {
      return nullptr;
    }
    if (c >= 64 && encodedString[i - 1] != '=') {
      return nullptr;
    }

    uint32_t triple = (a << 3 * 6) + (b << 2 * 6) + (c << 1 * 6) + (d << 0 * 6);

    if (j < outputLength) {
      output[j++] = (triple >> 2 * 8) & 0xFF;
    }
    if (j < outputLength) {
      output[j++] = (triple >> 1 * 8) & 0xFF;
    }
    if (j < outputLength) {
      output[j++] = (triple >> 0 * 8) & 0xFF;
    }
  }

  auto result = Data::MakeAdopt(output.release(), outputLength);
  if (result == nullptr) {
    budget->reject("base64 decoded data ownership failed");
    return nullptr;
  }
  return RetainAllocation(std::move(result), std::move(storage));
}

std::shared_ptr<Data> Base64Decode(std::string_view encodedString) {
  return DecodeBase64Range(encodedString, 0, encodedString.size(),
                           std::numeric_limits<size_t>::max());
}

bool IsDataUri(std::string_view uri) {
  static constexpr const char* DATA_SCHEME = "data:";
  static constexpr size_t DATA_SCHEME_LENGTH = 5;
  if (uri.size() < DATA_SCHEME_LENGTH) {
    return false;
  }
  for (size_t i = 0; i < DATA_SCHEME_LENGTH; i++) {
    if (std::tolower(static_cast<unsigned char>(uri[i])) != DATA_SCHEME[i]) {
      return false;
    }
  }
  return true;
}

// Returns the offset of the base64 payload inside a `data:` URI, or std::string::npos when the
// URI is not a base64-encoded one. The scheme is compared case-insensitively because RFC 3986
// makes URI schemes case-insensitive, and a hand-authored `DATA:` reaches the same callers.
// Only a complete ASCII-case-insensitive `base64` parameter before the first comma is a marker.
static size_t Base64PayloadOffset(std::string_view dataURI) {
  static constexpr const char* DATA_SCHEME = "data:";
  static constexpr size_t DATA_SCHEME_LENGTH = 5;
  if (dataURI.size() < DATA_SCHEME_LENGTH) {
    return std::string::npos;
  }
  for (size_t i = 0; i < DATA_SCHEME_LENGTH; i++) {
    if (std::tolower(static_cast<unsigned char>(dataURI[i])) != DATA_SCHEME[i]) {
      return std::string::npos;
    }
  }
  auto commaPos = dataURI.find(',');
  if (commaPos == std::string::npos) {
    return std::string::npos;
  }
  auto metadata = ToLowerAscii(std::string(dataURI.substr(5, commaPos - 5)));
  auto parameterPos = metadata.find(';');
  while (parameterPos != std::string::npos) {
    auto parameterEnd = metadata.find(';', parameterPos + 1);
    auto parameterLength =
        parameterEnd == std::string::npos ? std::string::npos : parameterEnd - parameterPos - 1;
    if (metadata.substr(parameterPos + 1, parameterLength) == "base64") {
      return commaPos + 1;
    }
    parameterPos = parameterEnd;
  }
  return std::string_view::npos;
}

std::shared_ptr<Data> DecodeBase64DataURI(std::string_view dataURI) {
  auto payloadOffset = Base64PayloadOffset(dataURI);
  if (payloadOffset == std::string::npos) {
    return nullptr;
  }
  return DecodeBase64Range(dataURI, payloadOffset, dataURI.size() - payloadOffset,
                           std::numeric_limits<size_t>::max());
}

std::shared_ptr<Data> DecodeBase64DataURIPrefix(const std::string& dataURI, size_t maxBytes) {
  static constexpr size_t BASE64_CHARS_PER_GROUP = 4;
  static constexpr size_t BYTES_PER_BASE64_GROUP = 3;
  if (maxBytes == 0) {
    return nullptr;
  }
  auto payloadOffset = Base64PayloadOffset(dataURI);
  if (payloadOffset == std::string::npos) {
    return nullptr;
  }
  auto payloadLength = dataURI.size() - payloadOffset;
  size_t groupCount = maxBytes / BYTES_PER_BASE64_GROUP + (maxBytes % BYTES_PER_BASE64_GROUP != 0);
  if (groupCount <= payloadLength / BASE64_CHARS_PER_GROUP) {
    payloadLength = groupCount * BASE64_CHARS_PER_GROUP;
  }
  if (payloadLength == 0) {
    return nullptr;
  }
  return DecodeBase64Range(dataURI, payloadOffset, payloadLength, maxBytes);
}

std::string Base64Encode(const uint8_t* data, size_t length) {
  static const char encodingTable[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  auto budget = GetAllocationBudget();
  size_t groups = length / 3 + (length % 3 != 0);
  size_t outputLength = 0;
  if ((data == nullptr && length != 0) || !CheckedAllocationSize(groups, 4, &outputLength) ||
      outputLength == std::numeric_limits<size_t>::max()) {
    budget->reject("base64 encoded byte size is invalid");
    return {};
  }
  AllocationReservation encoded(budget, AllocationKind::OutputBytes);
  AllocationReservation storage(budget, AllocationKind::WorkingBytes);
  if (!encoded.resize(outputLength) || !storage.resize(outputLength + 1)) {
    return {};
  }
  std::string result(outputLength, '\0');
  encoded.commit();
  for (size_t i = 0, position = 0; i < length; i += 3) {
    uint32_t val = (data[i] << 16);
    if (i + 1 < length) val += (data[i + 1] << 8);
    if (i + 2 < length) val += data[i + 2];
    result[position++] = encodingTable[(val >> 18) & 0x3F];
    result[position++] = encodingTable[(val >> 12) & 0x3F];
    result[position++] = (i + 1 < length) ? encodingTable[(val >> 6) & 0x3F] : '=';
    result[position++] = (i + 2 < length) ? encodingTable[val & 0x3F] : '=';
  }
  return result;
}

}  // namespace pagx
