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
#include <memory>
#include <string>
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Node.h"
#include "pagx/utils/AllocationBudget.h"

namespace pagx {

enum class SVGBudgetKind : size_t {
  Instances,
  GeometryPoints,
  Glyphs,
  GeneratedElements,
  Samples,
  RasterPixels,
  EncodedBytes,
  CommonPeriodSegments,
  SourceOutputBytes,
  WorkingBytes,
  Count
};

/** Shares checked allocation quotas and the first failure across every export consumer. */
class SVGExportBudget : public AllocationBudget {
 public:
  explicit SVGExportBudget(const SVGBudget& limits) : limits(limits) {
  }

  bool reserve(AllocationKind kind, size_t amount) override {
    auto mapped = SourceKind(kind);
    if (mapped == SVGBudgetKind::Count) {
      reject("invalid source allocation quota");
      return false;
    }
    return consume(mapped, amount);
  }

  void release(AllocationKind kind, size_t amount) override {
    release(SourceKind(kind), amount);
  }

  size_t remaining(AllocationKind kind) const override {
    return remaining(SourceKind(kind));
  }

  void reject(const std::string& reason) override {
    reject(reason, {}, nullptr);
  }

  /** Reserves a quota before allocation without wrapping or accepting a partial result. */
  bool consume(SVGBudgetKind kind, size_t amount) {
    if (failed()) {
      return false;
    }
    auto index = static_cast<size_t>(kind);
    auto maximum = limit(kind);
    if (index >= counts.size() || counts[index] > maximum || amount > maximum - counts[index]) {
      reject(std::string("budget exceeded: ") + Name(kind));
      return false;
    }
    counts[index] += amount;
    return true;
  }

  /** Reserves a quota and attributes a rejection to the actual instance and source node. */
  bool consume(SVGBudgetKind kind, size_t amount, const std::string& path, const Node* node) {
    if (failed()) {
      return false;
    }
    auto index = static_cast<size_t>(kind);
    auto maximum = limit(kind);
    if (index >= counts.size() || counts[index] > maximum || amount > maximum - counts[index]) {
      reject(std::string("budget exceeded: ") + Name(kind), path, node);
      return false;
    }
    counts[index] += amount;
    return true;
  }

  /** Returns an over-reserved amount after the real allocation turned out smaller. */
  void release(SVGBudgetKind kind, size_t amount) {
    auto index = static_cast<size_t>(kind);
    if (failed() || index >= counts.size()) {
      return;
    }
    counts[index] = amount > counts[index] ? 0 : counts[index] - amount;
  }

  /** Returns the amount already charged to one quota. */
  size_t used(SVGBudgetKind kind) const {
    auto index = static_cast<size_t>(kind);
    return index < counts.size() ? counts[index] : 0;
  }

  /** Returns the unconsumed quota, or zero after a failure. */
  size_t remaining(SVGBudgetKind kind) const {
    auto index = static_cast<size_t>(kind);
    auto maximum = limit(kind);
    if (failed() || index >= counts.size() || counts[index] > maximum) {
      return 0;
    }
    return maximum - counts[index];
  }

  /** Retains the first failure together with its actual instance and source node. */
  void reject(const std::string& reason, const std::string& path, const Node* node = nullptr) {
    if (!failure.empty()) {
      return;
    }
    failure = reason;
    instancePath = path;
    source = node;
  }

  bool failed() const override {
    return !failure.empty();
  }

  const std::string& failureReason() const override {
    return failure;
  }

  const std::string& failureInstancePath() const {
    return instancePath;
  }

  const Node* failureNode() const {
    return source;
  }

  SVGBudget limits = {};

 private:
  static SVGBudgetKind SourceKind(AllocationKind kind) {
    switch (kind) {
      case AllocationKind::Glyphs:
        return SVGBudgetKind::Glyphs;
      case AllocationKind::GeometryPoints:
        return SVGBudgetKind::GeometryPoints;
      case AllocationKind::GeneratedElements:
        return SVGBudgetKind::GeneratedElements;
      case AllocationKind::Pixels:
        return SVGBudgetKind::RasterPixels;
      case AllocationKind::EncodedBytes:
        return SVGBudgetKind::EncodedBytes;
      case AllocationKind::OutputBytes:
        return SVGBudgetKind::SourceOutputBytes;
      case AllocationKind::WorkingBytes:
        return SVGBudgetKind::WorkingBytes;
      case AllocationKind::Count:
        return SVGBudgetKind::Count;
    }
    return SVGBudgetKind::Count;
  }

  size_t limit(SVGBudgetKind kind) const {
    switch (kind) {
      case SVGBudgetKind::Instances:
        return limits.maxInstances;
      case SVGBudgetKind::GeometryPoints:
        return limits.maxGeometryPoints;
      case SVGBudgetKind::Glyphs:
        return limits.maxGlyphs;
      case SVGBudgetKind::GeneratedElements:
        return limits.maxGeneratedElements;
      case SVGBudgetKind::Samples:
        return limits.maxTotalSamples;
      case SVGBudgetKind::RasterPixels:
        return limits.maxRasterPixels;
      case SVGBudgetKind::EncodedBytes:
        return limits.maxEncodedBytes;
      case SVGBudgetKind::CommonPeriodSegments:
        return limits.maxCommonPeriodSegments;
      case SVGBudgetKind::SourceOutputBytes:
        return limits.maxOutputBytes;
      case SVGBudgetKind::WorkingBytes:
        return AllocationLimits{}.maxWorkingBytes;
      case SVGBudgetKind::Count:
        return 0;
    }
    return 0;
  }

  static const char* Name(SVGBudgetKind kind) {
    switch (kind) {
      case SVGBudgetKind::Instances:
        return "maxInstances";
      case SVGBudgetKind::GeometryPoints:
        return "maxGeometryPoints";
      case SVGBudgetKind::Glyphs:
        return "maxGlyphs";
      case SVGBudgetKind::GeneratedElements:
        return "maxGeneratedElements";
      case SVGBudgetKind::Samples:
        return "maxTotalSamples";
      case SVGBudgetKind::RasterPixels:
        return "maxRasterPixels";
      case SVGBudgetKind::EncodedBytes:
        return "maxEncodedBytes";
      case SVGBudgetKind::CommonPeriodSegments:
        return "maxCommonPeriodSegments";
      case SVGBudgetKind::SourceOutputBytes:
        return "maxOutputBytes";
      case SVGBudgetKind::WorkingBytes:
        return "maxWorkingBytes";
      case SVGBudgetKind::Count:
        return "invalid quota";
    }
    return "invalid quota";
  }

  std::array<size_t, static_cast<size_t>(SVGBudgetKind::Count)> counts = {};
  std::string failure = {};
  std::string instancePath = {};
  const Node* source = nullptr;
};

}  // namespace pagx
