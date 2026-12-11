/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2023 Tencent. All rights reserved.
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

#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "base/utils/Log.h"
#include "pag/types.h"
#include "rendering/utils/BitmapBuffer.h"
#include "rendering/utils/LZ4Decoder.h"
#include "rendering/utils/LZ4Encoder.h"
#include "tgfx/core/Buffer.h"
#include "tgfx/core/ImageInfo.h"

namespace pag {
class DiskCache;
struct AsyncFrameSnapshot;

/**
 * Owns the file handle of a SequenceFile so that it may outlive the SequenceFile object. The actual
 * fclose() can therefore run asynchronously on the DiskIOWorker, while a caller that wants to open
 * the same cache file again can still make sure the pending close has flushed the file.
 */
class SequenceFileHandle {
 public:
  explicit SequenceFileHandle(FILE* file) : file(file) {
  }

  ~SequenceFileHandle() {
    close();
  }

  /**
   * Closes the file if it is still open, otherwise waits for the close that is already running to
   * finish. Returns only after the file has been closed.
   */
  void close() {
    std::lock_guard<std::mutex> autoLock(locker);
    if (file == nullptr) {
      return;
    }
    if (fclose(file) != 0) {
      LOGE("SequenceFileHandle::close() failed to flush the sequence file to disk!");
    }
    file = nullptr;
  }

 private:
  std::mutex locker = {};
  FILE* file = nullptr;
};

struct FrameLocation {
  size_t offset = 0;
  size_t size = 0;
};

enum class CompressionType {
  LZ4 = 1,
  LZ4_APPLE = 2,
};

enum class SequenceCacheReadStatus {
  Hit,
  Miss,
  Busy,
  Failed,
};

/**
 * SequenceFile provides a utility to read and write image frames in a disk file.
 */
class SequenceFile {
 public:
  ~SequenceFile();

  /**
   * Returns the ImageInfo of the sequence.
   */
  tgfx::ImageInfo info() const {
    return _info;
  }

  /**
   * Returns the width of the sequence.
   */
  int width() const {
    return _info.width();
  }

  /**
   * Returns the height of the sequence.
   */
  int height() const {
    return _info.height();
  }

  /**
   * Returns the number of frames in the sequence.
   */
  uint32_t numFrames() const {
    return _numFrames;
  }

  /**
   * Returns the frame rate of the sequence.
   */
  float frameRate() const {
    return _frameRate;
  }

  /**
   * Returns the static time ranges of the sequence.
   */
  const std::vector<TimeRange>& staticTimeRanges() const {
    return _staticTimeRanges;
  }

  /**
   * Returns the file size of the sequence.
   */
  size_t fileSize();

  /**
   * Returns true if the sequence file already has all frames cached.
   */
  bool isComplete();

  /**
   * Reads an image frame from the sequence into the specified pixel address. Returns false if the
   * specified index is empty or the bitmap info is different from ours.
   */
  bool readFrame(int index, std::shared_ptr<BitmapBuffer> bitmap);

  /**
   * Writes an image frame in the pixel address into the sequence.Returns false if the specified
   * index is not empty or the bitmap info is different from ours, and leave the sequence unchanged.
   */
  bool writeFrame(int index, std::shared_ptr<BitmapBuffer> bitmap);

  /**
   * Reads a committed frame or immutable pending snapshot, returning Hit when pixels are read.
   * Returns Busy instead of waiting for IO on an incomplete cache, Miss for an uncached frame,
   * or Failed for invalid input or read failure. Complete caches retain blocking reads.
   */
  SequenceCacheReadStatus tryReadFrame(int index, std::shared_ptr<BitmapBuffer> bitmap);

  /** Copies a complete frame for best-effort caching. Returns false when capacity is full.
   * Queued frames are not counted as committed. Rendering never waits for the returned write. */
  bool writeFrameAsync(int index, std::shared_ptr<BitmapBuffer> bitmap);

 private:
  std::mutex locker = {};
  std::mutex ioLocker = {};
  std::weak_ptr<SequenceFile> weakThis = {};
  std::shared_ptr<AsyncFrameSnapshot> pendingSnapshot = nullptr;
  int pendingIndex = -1;
  bool cacheWriteFailed = false;
  bool asyncBudgetRejectionReported = false;
  DiskCache* diskCache = nullptr;
  uint32_t fileID = 0;
  // `handle` owns the FILE*, while `file` is a non-owning alias of handle->file used by all IO
  // under `ioLocker`. The alias is invalidated only in the constructor right after handle->close(),
  // and the handle is otherwise closed after this object is destroyed, so `file` is valid for the
  // whole lifetime of this object. Never close the handle while this object may still use `file`.
  FILE* file = nullptr;
  std::shared_ptr<SequenceFileHandle> handle = nullptr;
  size_t _fileSize = 0;
  CompressionType compressionType = CompressionType::LZ4;
  tgfx::ImageInfo _info = {};
  int _numFrames = 0;
  float _frameRate = 30.0f;
  std::vector<TimeRange> _staticTimeRanges = {};
  int cachedFrames = 0;
  std::vector<FrameLocation> frames = {};
  tgfx::Buffer scratchBuffer = {};
  std::unique_ptr<LZ4Decoder> decoder = nullptr;
  std::unique_ptr<LZ4Encoder> encoder = nullptr;

  static std::shared_ptr<SequenceFile> Open(const std::string& filePath,
                                            const tgfx::ImageInfo& info, int frameCount,
                                            float frameRate,
                                            const std::vector<TimeRange>& staticTimeRanges);

  SequenceFile(const std::string& filePath, const tgfx::ImageInfo& info, int frameCount,
               float frameRate, std::vector<TimeRange> staticTimeRanges);

  bool readFramesFromFile();
  SequenceCacheReadStatus readFrameInternal(int index, std::shared_ptr<BitmapBuffer> bitmap,
                                            bool nonBlocking);
  bool writeFrameInternal(int index, std::shared_ptr<BitmapBuffer> bitmap,
                          const std::shared_ptr<AsyncFrameSnapshot>& snapshot);
  void finishAsyncWrite(int index, const std::shared_ptr<AsyncFrameSnapshot>& snapshot);
  bool writeFileHead();
  size_t compressFrame(int index, const void* pixels, size_t byteSize);
  bool checkScratchBuffer();
  bool compatible(const tgfx::ImageInfo& info, int frameCount, float frameRate,
                  const std::vector<TimeRange>& staticTimeRanges);

  friend class DiskCache;
};
}  // namespace pag
