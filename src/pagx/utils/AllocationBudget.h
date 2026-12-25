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

#include <array>
#include <limits>
#include <memory>
#include <string>
#include <utility>

namespace pagx {

enum class AllocationKind {
  Glyphs,
  GeometryPoints,
  GeneratedElements,
  Pixels,
  EncodedBytes,
  OutputBytes,
  WorkingBytes,
  Count
};

struct AllocationLimits {
  size_t maxGlyphs = 1000000;
  size_t maxGeometryPoints = 1000000;
  size_t maxGeneratedElements = 200000;
  size_t maxPixels = 67108864;
  size_t maxEncodedBytes = 67108864;
  size_t maxOutputBytes = 67108864;
  size_t maxWorkingBytes = 536870912;
};

/** Bounds source-owned allocations without coupling the renderer to an output format. */
class AllocationBudget {
 public:
  virtual ~AllocationBudget() = default;
  virtual bool reserve(AllocationKind kind, size_t amount) = 0;
  virtual void release(AllocationKind kind, size_t amount) = 0;
  virtual size_t remaining(AllocationKind kind) const = 0;
  virtual bool failed() const = 0;
  virtual const std::string& failureReason() const = 0;
  virtual void reject(const std::string& reason) = 0;
};

/** Retains committed logical quotas; only working storage and unused upper bounds are released. */
class SourceAllocationBudget : public AllocationBudget {
 public:
  explicit SourceAllocationBudget(AllocationLimits limits = {}) : limits(std::move(limits)) {
  }

  bool reserve(AllocationKind kind, size_t amount) override {
    auto index = static_cast<size_t>(kind);
    if (failed()) {
      return false;
    }
    if (index >= counts.size()) {
      reject("invalid source allocation quota");
      return false;
    }
    auto maximum = limit(kind);
    if (counts[index] > maximum || amount > maximum - counts[index]) {
      reject(std::string("source allocation budget exceeded: ") + Name(kind));
      return false;
    }
    counts[index] += amount;
    return true;
  }

  void release(AllocationKind kind, size_t amount) override {
    auto index = static_cast<size_t>(kind);
    if (index < counts.size()) {
      counts[index] = amount > counts[index] ? 0 : counts[index] - amount;
    }
  }

  size_t remaining(AllocationKind kind) const override {
    auto index = static_cast<size_t>(kind);
    auto maximum = limit(kind);
    return failed() || index >= counts.size() || counts[index] > maximum ? 0
                                                                         : maximum - counts[index];
  }

  bool failed() const override {
    return !failure.empty();
  }

  const std::string& failureReason() const override {
    return failure;
  }

  void reject(const std::string& reason) override {
    if (failure.empty()) {
      failure = reason;
    }
  }

  static const char* Name(AllocationKind kind) {
    switch (kind) {
      case AllocationKind::Glyphs:
        return "glyphs";
      case AllocationKind::GeometryPoints:
        return "geometry points";
      case AllocationKind::GeneratedElements:
        return "generated elements";
      case AllocationKind::Pixels:
        return "pixels";
      case AllocationKind::EncodedBytes:
        return "encoded bytes";
      case AllocationKind::OutputBytes:
        return "output bytes";
      case AllocationKind::WorkingBytes:
        return "working bytes";
      case AllocationKind::Count:
        return "invalid quota";
    }
    return "invalid quota";
  }

 private:
  size_t limit(AllocationKind kind) const {
    AllocationLimits defaults = {};
    switch (kind) {
      case AllocationKind::Glyphs:
        return limits.maxGlyphs == 0 ? defaults.maxGlyphs : limits.maxGlyphs;
      case AllocationKind::GeometryPoints:
        return limits.maxGeometryPoints == 0 ? defaults.maxGeometryPoints
                                             : limits.maxGeometryPoints;
      case AllocationKind::GeneratedElements:
        return limits.maxGeneratedElements == 0 ? defaults.maxGeneratedElements
                                                : limits.maxGeneratedElements;
      case AllocationKind::Pixels:
        return limits.maxPixels == 0 ? defaults.maxPixels : limits.maxPixels;
      case AllocationKind::EncodedBytes:
        return limits.maxEncodedBytes == 0 ? defaults.maxEncodedBytes : limits.maxEncodedBytes;
      case AllocationKind::OutputBytes:
        return limits.maxOutputBytes == 0 ? defaults.maxOutputBytes : limits.maxOutputBytes;
      case AllocationKind::WorkingBytes:
        return limits.maxWorkingBytes == 0 ? defaults.maxWorkingBytes : limits.maxWorkingBytes;
      case AllocationKind::Count:
        return 0;
    }
    return 0;
  }

  AllocationLimits limits = {};
  std::array<size_t, static_cast<size_t>(AllocationKind::Count)> counts = {};
  std::string failure = {};
};

/** Borrows the caller's source budget through nested layout, shaping and encoding calls. */
class ScopedAllocationBudget {
 public:
  explicit ScopedAllocationBudget(std::shared_ptr<AllocationBudget> budget)
      : previous(CurrentSlot()) {
    CurrentSlot() = std::move(budget);
  }

  ~ScopedAllocationBudget() {
    CurrentSlot() = std::move(previous);
  }

  ScopedAllocationBudget(const ScopedAllocationBudget&) = delete;
  ScopedAllocationBudget& operator=(const ScopedAllocationBudget&) = delete;

  static std::shared_ptr<AllocationBudget> Current() {
    return CurrentSlot();
  }

 private:
  static std::shared_ptr<AllocationBudget>& CurrentSlot() {
    static thread_local std::shared_ptr<AllocationBudget> current = nullptr;
    return current;
  }

  std::shared_ptr<AllocationBudget> previous = nullptr;
};

inline std::shared_ptr<AllocationBudget> GetAllocationBudget() {
  auto budget = ScopedAllocationBudget::Current();
  return budget != nullptr ? budget : std::make_shared<SourceAllocationBudget>();
}

inline bool CheckedAllocationSize(size_t count, size_t elementSize, size_t* bytes) {
  if (bytes == nullptr ||
      (elementSize != 0 && count > std::numeric_limits<size_t>::max() / elementSize)) {
    return false;
  }
  *bytes = count * elementSize;
  return true;
}

inline bool CheckAllocationCount(const std::shared_ptr<AllocationBudget>& budget,
                                 AllocationKind kind, size_t amount) {
  if (budget == nullptr || budget->failed()) {
    return false;
  }
  if (amount > budget->remaining(kind)) {
    budget->reject(std::string("source allocation budget exceeded: ") +
                   SourceAllocationBudget::Name(kind));
    return false;
  }
  return true;
}

/** Keeps a live-storage reservation attached to an owned product or a temporary operation. */
class AllocationReservation {
 public:
  AllocationReservation(std::shared_ptr<AllocationBudget> budget, AllocationKind kind)
      : budget(std::move(budget)), kind(kind) {
  }

  ~AllocationReservation() {
    if (budget != nullptr && (!committed || kind == AllocationKind::WorkingBytes)) {
      budget->release(kind, amount);
    }
  }

  AllocationReservation(const AllocationReservation&) = delete;
  AllocationReservation& operator=(const AllocationReservation&) = delete;

  bool resize(size_t value) {
    if (budget == nullptr || budget->failed()) {
      return false;
    }
    if (committed && kind != AllocationKind::WorkingBytes && value < amount) {
      budget->reject("committed source allocation quota cannot be released");
      return false;
    }
    if (value > amount) {
      if (!budget->reserve(kind, value - amount)) {
        return false;
      }
    } else {
      budget->release(kind, amount - value);
    }
    amount = value;
    return true;
  }

  bool grow(size_t value) {
    if (budget == nullptr) {
      return false;
    }
    if (value > std::numeric_limits<size_t>::max() - amount) {
      budget->reject("source allocation byte size overflow");
      return false;
    }
    return resize(amount + value);
  }

  /** Commits an actual logical allocation; destroying its storage cannot refund the session quota. */
  void commit() {
    committed = true;
  }

  size_t size() const {
    return amount;
  }

 private:
  std::shared_ptr<AllocationBudget> budget = nullptr;
  AllocationKind kind = AllocationKind::WorkingBytes;
  size_t amount = 0;
  bool committed = false;
};

template <typename T>
struct AllocatedObject {
  std::shared_ptr<T> object = nullptr;
  std::shared_ptr<AllocationReservation> storage = nullptr;
};

/** Keeps storage accounting alive for the same lifetime as the immutable shared product. */
template <typename T>
std::shared_ptr<T> RetainAllocation(std::shared_ptr<T> object,
                                    std::shared_ptr<AllocationReservation> storage) {
  if (object == nullptr || storage == nullptr) {
    return object;
  }
  auto owner = std::make_shared<AllocatedObject<T>>();
  owner->object = std::move(object);
  owner->storage = std::move(storage);
  return std::shared_ptr<T>(owner, owner->object.get());
}

}  // namespace pagx
