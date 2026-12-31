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

#include "EditableIndices.h"

namespace pag {
void ReadEditableIndices(DecodeStream* stream) {
  auto context = static_cast<CodecContext*>(stream->context);
  auto count = stream->readEncodedArrayLength();
  context->editableImages = new std::vector<int>(count);
  for (uint32_t i = 0; i < count; i++) {
    if (stream->context->hasException()) {
      return;
    }
    context->editableImages->at(i) = stream->readEncodedInt32();
  }
  count = stream->readEncodedArrayLength();
  context->editableTexts = new std::vector<int>(count);
  for (uint32_t i = 0; i < count; i++) {
    if (stream->context->hasException()) {
      return;
    }
    context->editableTexts->at(i) = stream->readEncodedInt32();
  }
}

static bool IsDefaultIndices(const std::vector<int>* indices, int count) {
  if (indices == nullptr) {
    return true;
  }
  if (indices->size() != static_cast<size_t>(count)) {
    return false;
  }
  for (int i = 0; i < count; i++) {
    if (indices->at(i) != i) {
      return false;
    }
  }
  return true;
}

static void WriteIndices(EncodeStream* stream, const std::vector<int>* indices, int count) {
  if (indices == nullptr) {
    stream->writeEncodedUint32(static_cast<uint32_t>(count));
    for (int i = 0; i < count; i++) {
      stream->writeEncodedInt32(i);
    }
    return;
  }
  stream->writeEncodedUint32(static_cast<uint32_t>(indices->size()));
  for (int index : *indices) {
    stream->writeEncodedInt32(index);
  }
}

bool HasDefaultEditableIndices(const File* file) {
  return IsDefaultIndices(file->editableImages, file->numImages()) &&
         IsDefaultIndices(file->editableTexts, file->numTexts());
}

TagCode WriteEditableIndices(EncodeStream* stream, const File* file) {
  WriteIndices(stream, file->editableImages, file->numImages());
  WriteIndices(stream, file->editableTexts, file->numTexts());
  return TagCode::EditableIndices;
}
}  // namespace pag
