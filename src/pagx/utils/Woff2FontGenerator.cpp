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

#include "pagx/utils/Woff2FontGenerator.h"
#include <woff2/encode.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/PathData.h"
#include "pagx/utils/AllocationBudget.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"

namespace pagx {

static constexpr int MinOpenTypeUnitsPerEm = 16;
static constexpr int MaxOpenTypeUnitsPerEm = 16384;

struct FontExportMetrics {
  int sourceUnitsPerEm = 1;
  uint16_t exportUnitsPerEm = MinOpenTypeUnitsPerEm;
  float designScale = 1.0f;
  uint8_t bitmapPpem = 1;
  float bitmapMetricScale = 1.0f;
};

static uint16_t RoundToU16(float value) {
  if (!std::isfinite(value) || value <= 0.0f) {
    return 0;
  }
  if (value >= static_cast<float>(std::numeric_limits<uint16_t>::max())) {
    return std::numeric_limits<uint16_t>::max();
  }
  return static_cast<uint16_t>(std::round(value));
}

static int16_t ClampToI16(float value) {
  if (!std::isfinite(value)) {
    return 0;
  }
  if (value <= static_cast<float>(std::numeric_limits<int16_t>::min())) {
    return std::numeric_limits<int16_t>::min();
  }
  if (value >= static_cast<float>(std::numeric_limits<int16_t>::max())) {
    return std::numeric_limits<int16_t>::max();
  }
  return static_cast<int16_t>(value);
}

static FontExportMetrics ResolveFontExportMetrics(const Font* font) {
  FontExportMetrics metrics;
  if (font == nullptr) {
    return metrics;
  }
  metrics.sourceUnitsPerEm = font->unitsPerEm > 0 ? font->unitsPerEm : 1;
  metrics.exportUnitsPerEm = static_cast<uint16_t>(
      std::clamp(metrics.sourceUnitsPerEm, MinOpenTypeUnitsPerEm, MaxOpenTypeUnitsPerEm));
  metrics.designScale =
      static_cast<float>(metrics.exportUnitsPerEm) / static_cast<float>(metrics.sourceUnitsPerEm);
  auto bitmapPpem = std::clamp(metrics.sourceUnitsPerEm, 1, 255);
  metrics.bitmapPpem = static_cast<uint8_t>(bitmapPpem);
  metrics.bitmapMetricScale =
      static_cast<float>(metrics.bitmapPpem) / static_cast<float>(metrics.sourceUnitsPerEm);
  return metrics;
}

class FontEncodingAllocation {
 public:
  explicit FontEncodingAllocation(std::shared_ptr<AllocationBudget> budget)
      : budget(std::move(budget)), storage(this->budget, AllocationKind::WorkingBytes),
        previous(CurrentSlot()) {
    CurrentSlot() = this;
  }

  ~FontEncodingAllocation() {
    CurrentSlot() = previous;
  }

  bool append(size_t current, size_t amount) {
    size_t bytes = 0;
    if (amount > std::numeric_limits<size_t>::max() - current ||
        !CheckAllocationCount(budget, AllocationKind::EncodedBytes, current + amount) ||
        !CheckedAllocationSize(amount, 2, &bytes)) {
      budget->reject("font encoding allocation size overflow");
      return false;
    }
    return storage.grow(bytes);
  }

  bool reserveStorage(size_t bytes) {
    return storage.grow(bytes);
  }

  static FontEncodingAllocation* Current() {
    return CurrentSlot();
  }

 private:
  static FontEncodingAllocation*& CurrentSlot() {
    static thread_local FontEncodingAllocation* current = nullptr;
    return current;
  }

  std::shared_ptr<AllocationBudget> budget = nullptr;
  AllocationReservation storage;
  FontEncodingAllocation* previous = nullptr;
};

static bool ReserveFontBytes(size_t current, size_t amount) {
  auto* allocation = FontEncodingAllocation::Current();
  return allocation != nullptr && allocation->append(current, amount);
}

static bool ReserveFontStorage(size_t count, size_t elementSize) {
  size_t bytes = 0;
  auto* allocation = FontEncodingAllocation::Current();
  if (!CheckedAllocationSize(count, elementSize, &bytes) || allocation == nullptr) {
    GetAllocationBudget()->reject("font metadata allocation size overflow");
    return false;
  }
  return allocation->reserveStorage(bytes);
}

static bool AppendFontBytes(std::vector<uint8_t>& output, const std::vector<uint8_t>& input) {
  if (!ReserveFontBytes(output.size(), input.size())) {
    return false;
  }
  output.insert(output.end(), input.begin(), input.end());
  return true;
}

// --- Big-endian write helpers ---

static void WriteU8(std::vector<uint8_t>& buf, uint8_t v) {
  if (ReserveFontBytes(buf.size(), 1)) {
    buf.push_back(v);
  }
}

static void WriteU16(std::vector<uint8_t>& buf, uint16_t v) {
  WriteU8(buf, static_cast<uint8_t>(v >> 8));
  WriteU8(buf, static_cast<uint8_t>(v));
}

static void WriteI16(std::vector<uint8_t>& buf, int16_t v) {
  WriteU16(buf, static_cast<uint16_t>(v));
}

static void WriteU32(std::vector<uint8_t>& buf, uint32_t v) {
  WriteU8(buf, static_cast<uint8_t>(v >> 24));
  WriteU8(buf, static_cast<uint8_t>(v >> 16));
  WriteU8(buf, static_cast<uint8_t>(v >> 8));
  WriteU8(buf, static_cast<uint8_t>(v));
}

static void WriteI8(std::vector<uint8_t>& buf, int8_t v) {
  WriteU8(buf, static_cast<uint8_t>(v));
}

static void WriteTag(std::vector<uint8_t>& buf, const char* tag) {
  WriteU8(buf, static_cast<uint8_t>(tag[0]));
  WriteU8(buf, static_cast<uint8_t>(tag[1]));
  WriteU8(buf, static_cast<uint8_t>(tag[2]));
  WriteU8(buf, static_cast<uint8_t>(tag[3]));
}

static void PadTo4(std::vector<uint8_t>& buf) {
  size_t padding = (4 - buf.size() % 4) % 4;
  for (size_t index = 0; index < padding; ++index) {
    WriteU8(buf, 0);
  }
}

static uint32_t CalcChecksum(const uint8_t* data, size_t length) {
  uint32_t sum = 0;
  size_t numLongs = (length + 3) / 4;
  for (size_t i = 0; i < numLongs; i++) {
    uint32_t val = 0;
    for (int j = 0; j < 4; j++) {
      size_t idx = i * 4 + j;
      val <<= 8;
      if (idx < length) {
        val |= data[idx];
      }
    }
    sum += val;
  }
  return sum;
}

static bool ReadU16BE(const std::vector<uint8_t>& data, size_t offset, uint16_t* value) {
  if (value == nullptr || offset + 2 > data.size()) {
    return false;
  }
  *value = static_cast<uint16_t>((data[offset] << 8) | data[offset + 1]);
  return true;
}

static bool ReadU32BE(const std::vector<uint8_t>& data, size_t offset, uint32_t* value) {
  if (value == nullptr || offset + 4 > data.size()) {
    return false;
  }
  *value = (static_cast<uint32_t>(data[offset]) << 24) |
           (static_cast<uint32_t>(data[offset + 1]) << 16) |
           (static_cast<uint32_t>(data[offset + 2]) << 8) | static_cast<uint32_t>(data[offset + 3]);
  return true;
}

static bool FindSFNTTable(const std::vector<uint8_t>& sfnt, const char* tag, uint32_t* tableOffset,
                          uint32_t* tableLength) {
  uint16_t numTables = 0;
  if (tag == nullptr || tableOffset == nullptr || tableLength == nullptr ||
      !ReadU16BE(sfnt, 4, &numTables)) {
    return false;
  }
  size_t recordOffset = 12;
  for (uint16_t i = 0; i < numTables; i++) {
    if (recordOffset + 16 > sfnt.size()) {
      return false;
    }
    if (std::memcmp(sfnt.data() + recordOffset, tag, 4) == 0) {
      if (!ReadU32BE(sfnt, recordOffset + 8, tableOffset) ||
          !ReadU32BE(sfnt, recordOffset + 12, tableLength)) {
        return false;
      }
      return static_cast<size_t>(*tableOffset) + static_cast<size_t>(*tableLength) <= sfnt.size();
    }
    recordOffset += 16;
  }
  return false;
}

static uint16_t ReadHeadUnitsPerEm(const std::vector<uint8_t>& sfnt) {
  uint32_t tableOffset = 0;
  uint32_t tableLength = 0;
  if (!FindSFNTTable(sfnt, "head", &tableOffset, &tableLength) || tableLength < 20) {
    return 0;
  }
  uint16_t unitsPerEm = 0;
  if (!ReadU16BE(sfnt, tableOffset + 18, &unitsPerEm)) {
    return 0;
  }
  return unitsPerEm;
}

// --- CFF number encoding ---

// Encodes an integer operand for a CFF DICT. The 5-byte form below is a DICT-only encoding:
// byte 29 introduces a 32-bit operand there, but inside a Type 2 charstring the same byte is
// the callgsubr operator. Charstrings must use EncodeCharStringNumber instead.
static void EncodeCFFInt(std::vector<uint8_t>& buf, int32_t val) {
  if (val >= -107 && val <= 107) {
    WriteU8(buf, static_cast<uint8_t>(val + 139));
  } else if (val >= 108 && val <= 1131) {
    int v = val - 108;
    WriteU8(buf, static_cast<uint8_t>((v >> 8) + 247));
    WriteU8(buf, static_cast<uint8_t>(v & 0xFF));
  } else if (val >= -1131 && val <= -108) {
    int v = -val - 108;
    WriteU8(buf, static_cast<uint8_t>((v >> 8) + 251));
    WriteU8(buf, static_cast<uint8_t>(v & 0xFF));
  } else {
    // 5-byte encoding: prefix 29 + 4-byte big-endian int (valid in DICT data only)
    WriteU8(buf, 29);
    WriteU8(buf, static_cast<uint8_t>((val >> 24) & 0xFF));
    WriteU8(buf, static_cast<uint8_t>((val >> 16) & 0xFF));
    WriteU8(buf, static_cast<uint8_t>((val >> 8) & 0xFF));
    WriteU8(buf, static_cast<uint8_t>(val & 0xFF));
  }
}

static void EncodeCFFFixed(std::vector<uint8_t>& buf, float val) {
  // CFF 16.16 fixed point: prefix 255 + 4 bytes
  int32_t fixed = static_cast<int32_t>(std::round(val * 65536.0f));
  WriteU8(buf, 255);
  WriteU8(buf, static_cast<uint8_t>((fixed >> 24) & 0xFF));
  WriteU8(buf, static_cast<uint8_t>((fixed >> 16) & 0xFF));
  WriteU8(buf, static_cast<uint8_t>((fixed >> 8) & 0xFF));
  WriteU8(buf, static_cast<uint8_t>(fixed & 0xFF));
}

// Largest magnitude a Type 2 charstring operand can carry. Both the 3-byte integer form and
// the integer part of the 16.16 fixed form are 16-bit signed. Path operators split movements
// above this limit before they reach the number encoder.
static constexpr float MaxCharStringOperand = 32767.0f;

// Largest number of segments a single design-space displacement may be split into. Bounding the
// segment count keeps the float-to-int conversion in emitLinearMovement well inside the int range
// and keeps the emitted charstring small.
static constexpr int MaxCharStringSegmentsPerEdge = 256;

// Largest magnitude accepted for a single design-space coordinate. Since a displacement is at most
// twice this bound, the segment count stays below MaxCharStringSegmentsPerEdge and the de
// Casteljau subdivision in emitCubic terminates within a few levels.
static constexpr float MaxCharStringCoordinate =
    MaxCharStringOperand * static_cast<float>(MaxCharStringSegmentsPerEdge) * 0.5f;

// Path attributes are parsed with strtof and are not range-checked, so a malformed document can
// hand the charstring writer NaN, infinity or arbitrarily large coordinates. Both the segment
// splitting in emitLinearMovement (out-of-range segment count) and the subdivision in emitCubic
// (a delta that stays non-finite forever) rely on every coordinate being finite and bounded, so
// validate all points once at the entry instead of guarding each helper.
static bool HasEncodableCoordinates(const PathData& path, float designScale) {
  for (const auto& point : path.points()) {
    float x = point.x * designScale;
    float y = point.y * designScale;
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > MaxCharStringCoordinate ||
        std::abs(y) > MaxCharStringCoordinate) {
      return false;
    }
  }
  return true;
}

// Encodes a number for a Type 2 charstring. The available forms are the 1- and 2-byte short
// integers, a 3-byte integer introduced by byte 28, and 16.16 fixed introduced by byte 255.
// Byte 29 is the callgsubr operator here, so the DICT 5-byte form must never be used: emitting
// it made rasterizers call a non-existent global subroutine and abandon the rest of the glyph,
// which dropped every glyph whose coordinate deltas exceeded the 2-byte range (common once
// unitsPerEm is larger than 1131).
static void EncodeCharStringNumber(std::vector<uint8_t>& buf, float val) {
  // All path deltas are split by CFFCharStringVisitor. Keep this clamp as a final guard against
  // floating-point roundoff at the limit, never as a substitute for advancing the interpreter.
  float clamped = std::clamp(val, -MaxCharStringOperand, MaxCharStringOperand);
  int32_t intVal = static_cast<int32_t>(std::round(clamped));
  if (std::abs(clamped - static_cast<float>(intVal)) >= 0.001f) {
    EncodeCFFFixed(buf, clamped);
    return;
  }
  if (intVal >= -107 && intVal <= 107) {
    WriteU8(buf, static_cast<uint8_t>(intVal + 139));
  } else if (intVal >= 108 && intVal <= 1131) {
    int v = intVal - 108;
    WriteU8(buf, static_cast<uint8_t>((v >> 8) + 247));
    WriteU8(buf, static_cast<uint8_t>(v & 0xFF));
  } else if (intVal >= -1131 && intVal <= -108) {
    int v = -intVal - 108;
    WriteU8(buf, static_cast<uint8_t>((v >> 8) + 251));
    WriteU8(buf, static_cast<uint8_t>(v & 0xFF));
  } else {
    // 3-byte encoding: prefix 28 + 2-byte big-endian signed int
    WriteU8(buf, 28);
    WriteU8(buf, static_cast<uint8_t>((intVal >> 8) & 0xFF));
    WriteU8(buf, static_cast<uint8_t>(intVal & 0xFF));
  }
}

// --- CFF INDEX structure ---

static void WriteOffsetValue(std::vector<uint8_t>& buf, uint32_t off, uint8_t offSize) {
  for (int i = offSize - 1; i >= 0; i--) {
    WriteU8(buf, static_cast<uint8_t>((off >> (i * 8)) & 0xFF));
  }
}

static void WriteCFFIndex(std::vector<uint8_t>& buf,
                          const std::vector<std::vector<uint8_t>>& items) {
  if (items.size() > std::numeric_limits<uint16_t>::max()) {
    GetAllocationBudget()->reject("font CFF index count overflow");
    return;
  }
  uint16_t count = static_cast<uint16_t>(items.size());
  WriteU16(buf, count);
  if (count == 0) {
    return;
  }
  // Calculate total data size to determine offSize
  size_t totalSize = 0;
  for (auto& item : items) {
    if (item.size() > std::numeric_limits<uint32_t>::max() - 1 - totalSize) {
      GetAllocationBudget()->reject("font CFF index byte size overflow");
      return;
    }
    totalSize += item.size();
  }
  uint8_t offSize;
  if (totalSize + 1 <= 0xFF) {
    offSize = 1;
  } else if (totalSize + 1 <= 0xFFFF) {
    offSize = 2;
  } else if (totalSize + 1 <= 0xFFFFFF) {
    offSize = 3;
  } else {
    offSize = 4;
  }
  WriteU8(buf, offSize);
  // Write offset array (1-based)
  uint32_t offset = 1;
  WriteOffsetValue(buf, offset, offSize);
  for (auto& item : items) {
    offset += static_cast<uint32_t>(item.size());
    WriteOffsetValue(buf, offset, offSize);
  }
  // Write data
  for (auto& item : items) {
    if (!AppendFontBytes(buf, item)) {
      return;
    }
  }
}

// --- CFF DICT encoding helpers ---

static void EncodeDictOperand(std::vector<uint8_t>& buf, int32_t val) {
  EncodeCFFInt(buf, val);
}

static void EncodeDictOperator(std::vector<uint8_t>& buf, uint8_t op) {
  WriteU8(buf, op);
}

// --- CharString building ---

struct CFFCharStringVisitor {
  std::vector<uint8_t>& cs;
  float designScale = 1.0f;
  float curX = 0.0f;
  float curY = 0.0f;

  CFFCharStringVisitor(std::vector<uint8_t>& output, float designScale)
      : cs(output), designScale(designScale), curX(0.0f), curY(0.0f) {
  }

  static bool DeltaFits(float delta) {
    return std::abs(delta) <= MaxCharStringOperand;
  }

  // Emits a straight movement as one or more equal segments. Repeating rmoveto is safe before
  // drawing a contour (the intermediate moves have no ink), and repeating rlineto preserves the
  // exact straight edge. Updating curX/curY after every emitted segment keeps our state aligned
  // with the Type 2 interpreter instead of pretending a clamped operand reached the target.
  void emitLinearMovement(float targetX, float targetY, uint8_t op) {
    if (GetAllocationBudget()->failed()) {
      return;
    }
    float startX = curX;
    float startY = curY;
    float maxDelta = std::max(std::abs(targetX - startX), std::abs(targetY - startY));
    // HasEncodableCoordinates bounds every coordinate, so maxDelta stays far below the range
    // where this conversion could overflow.
    int segmentCount = std::max(1, static_cast<int>(std::ceil(maxDelta / MaxCharStringOperand)));
    for (int index = 1; index <= segmentCount; index++) {
      if (GetAllocationBudget()->failed()) {
        return;
      }
      float amount = static_cast<float>(index) / static_cast<float>(segmentCount);
      float nextX = startX + (targetX - startX) * amount;
      float nextY = startY + (targetY - startY) * amount;
      EncodeCharStringNumber(cs, nextX - curX);
      EncodeCharStringNumber(cs, nextY - curY);
      WriteU8(cs, op);
      curX = nextX;
      curY = nextY;
    }
  }

  void emitCubic(float cp1X, float cp1Y, float cp2X, float cp2Y, float endX, float endY) {
    if (GetAllocationBudget()->failed()) {
      return;
    }
    float dx1 = cp1X - curX;
    float dy1 = cp1Y - curY;
    float dx2 = cp2X - cp1X;
    float dy2 = cp2Y - cp1Y;
    float dx3 = endX - cp2X;
    float dy3 = endY - cp2Y;
    if (DeltaFits(dx1) && DeltaFits(dy1) && DeltaFits(dx2) && DeltaFits(dy2) && DeltaFits(dx3) &&
        DeltaFits(dy3)) {
      EncodeCharStringNumber(cs, dx1);
      EncodeCharStringNumber(cs, dy1);
      EncodeCharStringNumber(cs, dx2);
      EncodeCharStringNumber(cs, dy2);
      EncodeCharStringNumber(cs, dx3);
      EncodeCharStringNumber(cs, dy3);
      WriteU8(cs, 8);  // rrcurveto
      curX = endX;
      curY = endY;
      return;
    }

    // De Casteljau subdivision at t=1/2 produces two cubics with the same outline and smaller
    // control-point deltas. Recursing only on oversized curves avoids adding points normally.
    float p01X = (curX + cp1X) * 0.5f;
    float p01Y = (curY + cp1Y) * 0.5f;
    float p12X = (cp1X + cp2X) * 0.5f;
    float p12Y = (cp1Y + cp2Y) * 0.5f;
    float p23X = (cp2X + endX) * 0.5f;
    float p23Y = (cp2Y + endY) * 0.5f;
    float p012X = (p01X + p12X) * 0.5f;
    float p012Y = (p01Y + p12Y) * 0.5f;
    float p123X = (p12X + p23X) * 0.5f;
    float p123Y = (p12Y + p23Y) * 0.5f;
    float midpointX = (p012X + p123X) * 0.5f;
    float midpointY = (p012Y + p123Y) * 0.5f;
    emitCubic(p01X, p01Y, p012X, p012Y, midpointX, midpointY);
    emitCubic(p123X, p123Y, p23X, p23Y, endX, endY);
  }

  void moveTo(float sourceX, float sourceY) {
    float targetX = sourceX * designScale;
    float targetY = -sourceY * designScale;
    emitLinearMovement(targetX, targetY, 21);  // rmoveto
  }

  void lineTo(float sourceX, float sourceY) {
    float targetX = sourceX * designScale;
    float targetY = -sourceY * designScale;
    emitLinearMovement(targetX, targetY, 5);  // rlineto
  }

  void quadTo(float sourceControlX, float sourceControlY, float sourceEndX, float sourceEndY) {
    // Degree-elevate quadratic to cubic:
    // CP1 = P0 + 2/3 * (QCP - P0)
    // CP2 = P2 + 2/3 * (QCP - P2)
    float qcpX = sourceControlX * designScale;
    float qcpY = -sourceControlY * designScale;
    float endX = sourceEndX * designScale;
    float endY = -sourceEndY * designScale;
    float cp1X = curX + (2.0f / 3.0f) * (qcpX - curX);
    float cp1Y = curY + (2.0f / 3.0f) * (qcpY - curY);
    float cp2X = endX + (2.0f / 3.0f) * (qcpX - endX);
    float cp2Y = endY + (2.0f / 3.0f) * (qcpY - endY);
    emitCubic(cp1X, cp1Y, cp2X, cp2Y, endX, endY);
  }

  void cubicTo(float sourceControl1X, float sourceControl1Y, float sourceControl2X,
               float sourceControl2Y, float sourceEndX, float sourceEndY) {
    float cp1X = sourceControl1X * designScale;
    float cp1Y = -sourceControl1Y * designScale;
    float cp2X = sourceControl2X * designScale;
    float cp2Y = -sourceControl2Y * designScale;
    float endX = sourceEndX * designScale;
    float endY = -sourceEndY * designScale;
    emitCubic(cp1X, cp1Y, cp2X, cp2Y, endX, endY);
  }
};

static void WriteTGFXPathToCharString(const tgfx::Path& path, CFFCharStringVisitor* visitor) {
  for (const auto& segment : path) {
    if (GetAllocationBudget()->failed()) {
      return;
    }
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        visitor->moveTo(segment.points[0].x, segment.points[0].y);
        break;
      case tgfx::PathVerb::Line:
        visitor->lineTo(segment.points[1].x, segment.points[1].y);
        break;
      case tgfx::PathVerb::Quad:
        visitor->quadTo(segment.points[1].x, segment.points[1].y, segment.points[2].x,
                        segment.points[2].y);
        break;
      case tgfx::PathVerb::Conic: {
        auto quads = tgfx::Path::ConvertConicToQuads(segment.points[0], segment.points[1],
                                                     segment.points[2], segment.conicWeight, 1);
        for (size_t i = 1; i + 1 < quads.size(); i += 2) {
          visitor->quadTo(quads[i].x, quads[i].y, quads[i + 1].x, quads[i + 1].y);
        }
        break;
      }
      case tgfx::PathVerb::Cubic:
        visitor->cubicTo(segment.points[1].x, segment.points[1].y, segment.points[2].x,
                         segment.points[2].y, segment.points[3].x, segment.points[3].y);
        break;
      case tgfx::PathVerb::Close:
      case tgfx::PathVerb::Done:
        break;
    }
  }
}

// Self-union avoids the empty-operand fast path; PathOps is foreign, so check its visible result
// before allocating owned charstrings in addition to reserving its source input.
std::optional<tgfx::Path> ResolveWoff2GlyphPath(const PathData& path) {
  auto budget = GetAllocationBudget();
  AllocationReservation geometry(budget, AllocationKind::GeometryPoints);
  AllocationReservation storage(budget, AllocationKind::WorkingBytes);
  size_t bytes = 0;
  size_t verbBytes = 0;
  if (!geometry.resize(path.countPoints()) ||
      !CheckedAllocationSize(path.countPoints(), 4 * sizeof(tgfx::Point), &bytes) ||
      !CheckedAllocationSize(path.verbs().size(), 8, &verbBytes) ||
      verbBytes > std::numeric_limits<size_t>::max() - bytes ||
      !storage.resize(bytes + verbBytes)) {
    return std::nullopt;
  }
  auto sourcePath = ToTGFX(path);
  geometry.commit();
  auto normalizedPath = sourcePath;
  if (!normalizedPath.addPath(sourcePath, tgfx::PathOp::Union)) {
    return std::nullopt;
  }
  size_t points = 0;
  for (const auto& segment : normalizedPath) {
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
      case tgfx::PathVerb::Line:
        ++points;
        break;
      case tgfx::PathVerb::Quad:
        points += 2;
        break;
      case tgfx::PathVerb::Cubic:
        points += 3;
        break;
      default:
        break;
    }
    if (!CheckAllocationCount(budget, AllocationKind::GeometryPoints, points)) {
      return std::nullopt;
    }
  }
  return normalizedPath;
}

static std::vector<uint8_t> BuildCharString(const PathData* path, const Point& offset,
                                            const FontExportMetrics& metrics) {
  std::vector<uint8_t> cs;
  // Unencodable outlines degrade to an endchar-only (blank) glyph, matching how a glyph without a
  // path is encoded. The alternative — writing overflowing or non-finite operands — corrupts the
  // interpreter's current point for the remainder of the contour, or never terminates.
  if (path == nullptr || path->isEmpty() || !HasEncodableCoordinates(*path, metrics.designScale)) {
    WriteU8(cs, 14);  // endchar
    return cs;
  }

  // Font glyphs can contain separate stroke contours that overlap each other. CoreText renders
  // those overlaps with parity semantics when they are carried directly into a CFF charstring,
  // which punches checkerboard holes out of CJK glyphs assembled from horizontal and vertical
  // strokes. Resolve the winding fill into a non-overlapping outline before encoding so winding
  // and parity rasterizers produce the same silhouette.
  auto normalizedPath = ResolveWoff2GlyphPath(*path);
  if (!normalizedPath.has_value()) {
    return {};
  }
  for (const auto& point : path->points()) {
    float x = (point.x + offset.x) * metrics.designScale;
    float y = (point.y + offset.y) * metrics.designScale;
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > MaxCharStringCoordinate ||
        std::abs(y) > MaxCharStringCoordinate) {
      return {};
    }
  }
  normalizedPath->transform(tgfx::Matrix::MakeTrans(offset.x, offset.y));

  // PAGX uses screen coordinates (Y axis points down), but CFF/OpenType uses typographic
  // coordinates (Y axis points up). Negate all Y values during charstring encoding.
  CFFCharStringVisitor visitor(cs, metrics.designScale);
  WriteTGFXPathToCharString(*normalizedPath, &visitor);

  WriteU8(cs, 14);  // endchar
  return cs;
}

std::vector<uint8_t> BuildWoff2GlyphCharString(const PathData& path, float designScale) {
  auto budget = GetAllocationBudget();
  ScopedAllocationBudget allocationScope(budget);
  FontEncodingAllocation fontAllocation(budget);
  FontExportMetrics metrics = {};
  metrics.designScale = designScale;
  auto result = BuildCharString(&path, {}, metrics);
  if (budget->failed()) {
    return {};
  }
  AllocationReservation encoded(budget, AllocationKind::EncodedBytes);
  if (!encoded.resize(result.size())) {
    return {};
  }
  encoded.commit();
  return result;
}

// --- Table builders ---

// Encodes a DICT operand in the fixed 5-byte (29-prefixed) form. Top DICT offsets must use this
// form regardless of magnitude: with variable-length encoding, offset values can cross DICT
// integer encoding boundaries (246/1131) as the serialized dict size changes, so the dict size
// and the offsets it encodes oscillate instead of converging in a fixed number of passes.
static void EncodeDictOffset(std::vector<uint8_t>& buf, uint32_t val) {
  auto v = static_cast<int32_t>(val);
  WriteU8(buf, 29);
  WriteU8(buf, static_cast<uint8_t>((v >> 24) & 0xFF));
  WriteU8(buf, static_cast<uint8_t>((v >> 16) & 0xFF));
  WriteU8(buf, static_cast<uint8_t>((v >> 8) & 0xFF));
  WriteU8(buf, static_cast<uint8_t>(v & 0xFF));
}

static std::vector<uint8_t> BuildCFFTopDict(uint32_t charsetOff, uint32_t charStringsOff,
                                            uint32_t privateDictSize, uint32_t privateDictOff) {
  std::vector<uint8_t> dict;
  EncodeDictOffset(dict, charsetOff);
  EncodeDictOperator(dict, 15);
  EncodeDictOffset(dict, charStringsOff);
  EncodeDictOperator(dict, 17);
  EncodeDictOffset(dict, privateDictSize);
  EncodeDictOffset(dict, privateDictOff);
  EncodeDictOperator(dict, 18);
  return dict;
}

static std::vector<uint8_t> BuildCFF(const Font* font, const std::string& familyName,
                                     const FontExportMetrics& metrics) {
  std::vector<uint8_t> cff;

  // Header: major=1, minor=0, hdrSize=4, offSize=1
  WriteU8(cff, 1);
  WriteU8(cff, 0);
  WriteU8(cff, 4);
  WriteU8(cff, 1);

  // Name INDEX
  std::vector<std::vector<uint8_t>> names;
  if (!ReserveFontStorage(1, sizeof(std::vector<uint8_t>)) ||
      !ReserveFontBytes(0, familyName.size())) {
    return {};
  }
  names.reserve(1);
  names.push_back(std::vector<uint8_t>(familyName.begin(), familyName.end()));
  WriteCFFIndex(cff, names);

  // Build CharStrings
  uint16_t numGlyphs = static_cast<uint16_t>(font->glyphs.size() + 1);  // +1 for .notdef

  // String INDEX: CFF has 391 standard strings (SID 0-390). The charset assigns SID 1
  // through numGlyphs-1 to each glyph, so SID 391 and above need custom strings.
  static constexpr uint16_t CFFStandardStringCount = 391;
  std::vector<std::vector<uint8_t>> stringEntries;
  if (numGlyphs > CFFStandardStringCount) {
    uint16_t extraCount = numGlyphs - CFFStandardStringCount;
    if (!ReserveFontStorage(extraCount, sizeof(std::vector<uint8_t>) + 32)) {
      return {};
    }
    stringEntries.reserve(extraCount);
    for (uint16_t i = 0; i < extraCount; i++) {
      auto name = "g" + std::to_string(CFFStandardStringCount + i);
      stringEntries.push_back(std::vector<uint8_t>(name.begin(), name.end()));
    }
  }

  // Global Subr INDEX
  std::vector<std::vector<uint8_t>> emptyIndex;

  std::vector<std::vector<uint8_t>> charStrings;
  if (!ReserveFontStorage(numGlyphs, sizeof(std::vector<uint8_t>))) {
    return {};
  }
  charStrings.reserve(numGlyphs);
  // .notdef glyph
  std::vector<uint8_t> notdef;
  WriteU8(notdef, 14);  // endchar
  charStrings.push_back(std::move(notdef));
  // Font glyphs
  for (auto* glyph : font->glyphs) {
    auto charString = BuildCharString(glyph->path, glyph->offset, metrics);
    if (charString.empty()) {
      return {};
    }
    charStrings.push_back(std::move(charString));
  }

  // Build charset (format 2: single range)
  std::vector<uint8_t> charset;
  WriteU8(charset, 2);                                      // format 2
  WriteU16(charset, 1);                                     // first SID
  WriteU16(charset, static_cast<uint16_t>(numGlyphs - 2));  // nLeft

  // Build Private DICT (minimal)
  std::vector<uint8_t> privateDict;
  // defaultWidthX = 0
  EncodeDictOperand(privateDict, 0);
  EncodeDictOperator(privateDict, 20);  // defaultWidthX (single-byte operator)
  // nominalWidthX = 0
  EncodeDictOperand(privateDict, 0);
  EncodeDictOperator(privateDict, 21);  // nominalWidthX (single-byte operator)

  // Now compute actual offsets and rebuild the CFF with correct Top DICT
  cff.clear();

  // Header
  WriteU8(cff, 1);
  WriteU8(cff, 0);
  WriteU8(cff, 4);
  WriteU8(cff, 1);

  // Name INDEX
  WriteCFFIndex(cff, names);

  // Serialize String INDEX
  std::vector<uint8_t> stringIndex;
  WriteCFFIndex(stringIndex, stringEntries);

  // Serialize Global Subr INDEX
  std::vector<uint8_t> globalSubrIndex;
  WriteCFFIndex(globalSubrIndex, emptyIndex);

  // Serialize CharStrings INDEX
  std::vector<uint8_t> charStringsData;
  WriteCFFIndex(charStringsData, charStrings);

  // Now compute offsets. Layout after header + Name INDEX:
  //   Top DICT INDEX
  //   String INDEX
  //   Global Subr INDEX
  //   charset
  //   CharStrings INDEX
  //   Private DICT
  //
  // BuildCFFTopDict encodes every operand in a fixed 5-byte form, so the Top DICT INDEX size is
  // independent of the offset values and the downstream offsets can be computed in one pass.

  size_t afterNameIndex = cff.size();

  auto topDict = BuildCFFTopDict(0, 0, 0, 0);
  std::vector<std::vector<uint8_t>> topDictItems;
  if (!ReserveFontStorage(1, sizeof(std::vector<uint8_t>)) ||
      !ReserveFontBytes(0, topDict.size())) {
    return {};
  }
  topDictItems.reserve(1);
  topDictItems.push_back(topDict);
  std::vector<uint8_t> topDictIndex;
  WriteCFFIndex(topDictIndex, topDictItems);

  size_t baseOffset =
      afterNameIndex + topDictIndex.size() + stringIndex.size() + globalSubrIndex.size();
  uint32_t charsetOffset = static_cast<uint32_t>(baseOffset);
  uint32_t charStringsOffset = static_cast<uint32_t>(baseOffset + charset.size());
  uint32_t privateDictOffset =
      static_cast<uint32_t>(baseOffset + charset.size() + charStringsData.size());

  auto finalDict = BuildCFFTopDict(charsetOffset, charStringsOffset,
                                   static_cast<uint32_t>(privateDict.size()), privateDictOffset);
  topDictItems.clear();
  if (!ReserveFontBytes(0, finalDict.size())) {
    return {};
  }
  topDictItems.push_back(finalDict);
  topDictIndex.clear();
  WriteCFFIndex(topDictIndex, topDictItems);

  if (!AppendFontBytes(cff, topDictIndex) || !AppendFontBytes(cff, stringIndex) ||
      !AppendFontBytes(cff, globalSubrIndex) || !AppendFontBytes(cff, charset) ||
      !AppendFontBytes(cff, charStringsData) || !AppendFontBytes(cff, privateDict)) {
    return {};
  }

  return cff;
}

static std::vector<uint8_t> BuildOS2(const FontExportMetrics& metrics, uint16_t firstChar,
                                     uint16_t lastChar) {
  std::vector<uint8_t> table;
  WriteU16(table, 4);    // version
  WriteI16(table, 0);    // xAvgCharWidth (placeholder)
  WriteU16(table, 400);  // usWeightClass (Regular)
  WriteU16(table, 5);    // usWidthClass (Medium)
  WriteU16(table, 0);    // fsType
  WriteI16(table, 0);    // ySubscriptXSize
  WriteI16(table, 0);    // ySubscriptYSize
  WriteI16(table, 0);    // ySubscriptXOffset
  WriteI16(table, 0);    // ySubscriptYOffset
  WriteI16(table, 0);    // ySuperscriptXSize
  WriteI16(table, 0);    // ySuperscriptYSize
  WriteI16(table, 0);    // ySuperscriptXOffset
  WriteI16(table, 0);    // ySuperscriptYOffset
  WriteI16(table, 0);    // yStrikeoutSize
  WriteI16(table, 0);    // yStrikeoutPosition
  WriteI16(table, 0);    // sFamilyClass
  // panose (10 bytes)
  for (int i = 0; i < 10; i++) {
    WriteU8(table, 0);
  }
  // ulUnicodeRange1-4: set bit 57 (PUA) -> ulUnicodeRange3 bit 25
  WriteU32(table, 0);           // ulUnicodeRange1
  WriteU32(table, 0);           // ulUnicodeRange2
  WriteU32(table, 0x02000000);  // ulUnicodeRange3 (bit 57 = PUA)
  WriteU32(table, 0);           // ulUnicodeRange4
  WriteTag(table, "    ");      // achVendID
  WriteU16(table, 0);           // fsSelection
  WriteU16(table, firstChar);   // usFirstCharIndex
  WriteU16(table, lastChar);    // usLastCharIndex
  auto upm = static_cast<int16_t>(metrics.exportUnitsPerEm);
  WriteI16(table, upm);                         // sTypoAscender
  WriteI16(table, 0);                           // sTypoDescender
  WriteI16(table, 0);                           // sTypoLineGap
  WriteU16(table, static_cast<uint16_t>(upm));  // usWinAscent
  WriteU16(table, 0);                           // usWinDescent
  WriteU32(table, 0);                           // ulCodePageRange1
  WriteU32(table, 0);                           // ulCodePageRange2
  WriteI16(table, 0);                           // sxHeight
  WriteI16(table, 0);                           // sCapHeight
  WriteU16(table, 0);                           // usDefaultChar
  WriteU16(table, 0x0020);                      // usBreakChar
  WriteU16(table, 1);                           // usMaxContext
  return table;
}

// Reports whether a caller-supplied Unicode mapping may be written into the generated cmap. The
// BMP rules keep the original format 4 acceptance set unchanged; supplementary planes must be
// scalar values that avoid plane-end noncharacters and private-use ranges.
static bool IsMappableCmapCodePoint(uint32_t code) {
  if (code == 0 || code == 0xFFFFu) {
    return false;
  }
  if (code >= 0xD800u && code <= 0xDFFFu) {
    return false;
  }
  if (code <= 0xFFFFu) {
    return code < 0xE000u || code > 0xF8FFu;
  }
  if (code > 0x10FFFFu || (code & 0xFFFFu) >= 0xFFFEu) {
    return false;
  }
  return (code < 0xF0000u || code > 0xFFFFDu) && (code < 0x100000u || code > 0x10FFFDu);
}

// Adds the PUA fallback for every glyph plus any verified Unicode mappings, BMP and supplementary
// alike. Invalid entries are skipped so a malformed map cannot break the PUA cmap.
static void BuildFontCmapMappings(const Font* font, const Woff2UnicodeMap* unicodeToGlyph,
                                  std::map<uint32_t, uint16_t>* mappings) {
  if (mappings == nullptr) {
    return;
  }
  mappings->clear();
  if (font == nullptr) {
    return;
  }
  auto mappedCount = static_cast<uint16_t>(font->glyphs.size());
  for (uint16_t index = 1; index <= mappedCount; index++) {
    (*mappings)[0xE000u + static_cast<uint32_t>(index) - 1u] = index;
  }
  if (unicodeToGlyph == nullptr) {
    return;
  }
  for (const auto& entry : *unicodeToGlyph) {
    auto code = entry.first;
    auto glyph = entry.second;
    if (!IsMappableCmapCodePoint(code) || glyph == 0 || glyph > mappedCount) {
      continue;
    }
    (*mappings)[code] = glyph;
  }
}

struct CmapSegment {
  uint16_t start = 0;
  uint16_t end = 0;
  uint16_t delta = 0;
};

struct CmapFormat12Group {
  uint32_t startCode = 0;
  uint32_t endCode = 0;
  uint32_t startGlyph = 0;
};

// Reports whether a final cmap entry can be encoded by the subtables built here. The PUA fallback
// range is accepted on purpose because BuildFontCmapMappings writes it, not caller input.
static bool IsEncodableCmapCodePoint(uint32_t code) {
  return code <= 0x10FFFFu && code != 0xFFFFu && (code < 0xD800u || code > 0xDFFFu);
}

// Encodes the sorted BMP mappings as format 4 segments, merging adjacent codepoints whose glyph
// delta is constant so the PUA fallback stays a single segment.
static std::vector<CmapSegment> BuildCmapFormat4Segments(
    const std::map<uint32_t, uint16_t>& mappings) {
  std::vector<CmapSegment> segments = {};
  for (const auto& entry : mappings) {
    if (entry.first > 0xFFFFu || entry.first == 0xFFFFu) {
      continue;
    }
    auto start = static_cast<uint16_t>(entry.first);
    auto delta = static_cast<uint16_t>(static_cast<uint32_t>(entry.second) - entry.first);
    if (!segments.empty()) {
      auto& previous = segments.back();
      if (previous.end != 0xFFFFu && start == static_cast<uint16_t>(previous.end + 1u) &&
          previous.delta == delta) {
        previous.end = start;
        continue;
      }
    }
    CmapSegment segment = {};
    segment.start = start;
    segment.end = start;
    segment.delta = delta;
    segments.push_back(segment);
  }
  return segments;
}

// Groups the complete mapping into format 12 sequential-map runs. The source map is ordered by
// code point, so groups are emitted in ascending, deterministic order.
static std::vector<CmapFormat12Group> BuildCmapFormat12Groups(
    const std::map<uint32_t, uint16_t>& mappings) {
  std::vector<CmapFormat12Group> groups = {};
  for (const auto& entry : mappings) {
    auto code = entry.first;
    auto glyph = static_cast<uint32_t>(entry.second);
    if (!IsEncodableCmapCodePoint(code)) {
      continue;
    }
    if (!groups.empty()) {
      auto& previous = groups.back();
      // endCode never exceeds 0x10FFFF, so the adjacency increment cannot overflow.
      if (code == previous.endCode + 1u &&
          glyph == previous.startGlyph + (code - previous.startCode)) {
        previous.endCode = code;
        continue;
      }
    }
    CmapFormat12Group group = {};
    group.startCode = code;
    group.endCode = code;
    group.startGlyph = glyph;
    groups.push_back(group);
  }
  return groups;
}

static bool HasSupplementaryCmapMapping(const std::map<uint32_t, uint16_t>& mappings) {
  for (const auto& entry : mappings) {
    if (entry.first > 0xFFFFu && IsEncodableCmapCodePoint(entry.first)) {
      return true;
    }
  }
  return false;
}

static bool ComputeCmapFormat4Length(size_t segmentCount, uint32_t* subtableLength) {
  if (subtableLength == nullptr || segmentCount >= 0xFFFFu) {
    return false;
  }
  uint32_t countWithSentinel = static_cast<uint32_t>(segmentCount) + 1u;
  uint32_t length = 16u + countWithSentinel * 8u;
  if (countWithSentinel > 0xFFFFu || length > 0xFFFFu) {
    return false;
  }
  *subtableLength = length;
  return true;
}

static bool ComputeCmapFormat12Length(size_t groupCount, uint32_t* subtableLength) {
  if (subtableLength == nullptr ||
      groupCount > (std::numeric_limits<uint32_t>::max() - 16u) / 12u) {
    return false;
  }
  *subtableLength = 16u + static_cast<uint32_t>(groupCount) * 12u;
  return true;
}

static void WriteCmapFormat4(std::vector<uint8_t>& table, const std::vector<CmapSegment>& segments,
                             uint32_t subtableLength) {
  uint32_t segmentCount = static_cast<uint32_t>(segments.size()) + 1u;
  uint32_t segmentCountX2 = segmentCount * 2u;
  uint16_t power = 1;
  uint16_t entrySelector = 0;
  while (static_cast<uint32_t>(power) * 2u <= segmentCount) {
    power = static_cast<uint16_t>(power * 2u);
    entrySelector++;
  }
  auto searchRange = static_cast<uint16_t>(power * 2u);
  auto rangeShift = static_cast<uint16_t>(segmentCountX2 - searchRange);

  WriteU16(table, 4);  // format
  WriteU16(table, static_cast<uint16_t>(subtableLength));
  WriteU16(table, 0);  // language
  WriteU16(table, static_cast<uint16_t>(segmentCountX2));
  WriteU16(table, searchRange);
  WriteU16(table, entrySelector);
  WriteU16(table, rangeShift);

  for (const auto& segment : segments) {
    WriteU16(table, segment.end);
  }
  WriteU16(table, 0xFFFF);
  WriteU16(table, 0);  // reservedPad

  for (const auto& segment : segments) {
    WriteU16(table, segment.start);
  }
  WriteU16(table, 0xFFFF);

  for (const auto& segment : segments) {
    WriteI16(table, static_cast<int16_t>(segment.delta));
  }
  WriteI16(table, 1);

  for (size_t index = 0; index < segments.size(); index++) {
    WriteU16(table, 0);
  }
  WriteU16(table, 0);
}

static void WriteCmapFormat12(std::vector<uint8_t>& table,
                              const std::vector<CmapFormat12Group>& groups,
                              uint32_t subtableLength) {
  WriteU16(table, 12);  // format
  WriteU16(table, 0);   // reserved
  WriteU32(table, subtableLength);
  WriteU32(table, 0);  // language
  WriteU32(table, static_cast<uint32_t>(groups.size()));
  for (const auto& group : groups) {
    WriteU32(table, group.startCode);
    WriteU32(table, group.endCode);
    WriteU32(table, group.startGlyph);
  }
}

// Emits the Windows BMP format 4 subtable for BMP mappings and, when a valid supplementary-plane
// mapping exists, an additional Windows Unicode full repertoire format 12 subtable covering the
// complete mapping. BMP-only fonts keep emitting the single format 4 record.
static std::vector<uint8_t> BuildCmap(const std::map<uint32_t, uint16_t>& mappings) {
  auto segments = BuildCmapFormat4Segments(mappings);
  uint32_t format4Length = 0;
  bool hasFormat4 = !segments.empty() && ComputeCmapFormat4Length(segments.size(), &format4Length);

  std::vector<CmapFormat12Group> groups = {};
  uint32_t format12Length = 0;
  bool hasFormat12 = false;
  if (HasSupplementaryCmapMapping(mappings)) {
    groups = BuildCmapFormat12Groups(mappings);
    hasFormat12 = !groups.empty() && ComputeCmapFormat12Length(groups.size(), &format12Length);
    if (!hasFormat12) {
      return {};
    }
  }
  if (!hasFormat4 && !hasFormat12) {
    return {};
  }

  uint32_t numTables = (hasFormat4 ? 1u : 0u) + (hasFormat12 ? 1u : 0u);
  uint32_t recordsEnd = 4u + 8u * numTables;
  uint32_t format4Offset = recordsEnd;
  uint32_t format12Offset = recordsEnd + (hasFormat4 ? format4Length : 0u);

  std::vector<uint8_t> table;
  // cmap header
  WriteU16(table, 0);  // version
  WriteU16(table, static_cast<uint16_t>(numTables));
  if (hasFormat4) {
    // Encoding record: platform 3 (Windows), encoding 1 (Unicode BMP)
    WriteU16(table, 3);  // platformID
    WriteU16(table, 1);  // encodingID
    WriteU32(table, format4Offset);
  }
  if (hasFormat12) {
    // Encoding record: platform 3 (Windows), encoding 10 (Unicode full repertoire)
    WriteU16(table, 3);   // platformID
    WriteU16(table, 10);  // encodingID
    WriteU32(table, format12Offset);
  }
  if (hasFormat4) {
    WriteCmapFormat4(table, segments, format4Length);
  }
  if (hasFormat12) {
    WriteCmapFormat12(table, groups, format12Length);
  }
  if (GetAllocationBudget()->failed()) {
    return {};
  }
  return table;
}

// OS/2 usFirstCharIndex and usLastCharIndex only hold 16-bit values. The smallest BMP mapping is
// always reported first; a font with any supplementary mapping reports 0xFFFF as its last index so
// consumers know the character set extends beyond the BMP.
static void ResolveOS2CharacterIndices(const std::map<uint32_t, uint16_t>& mappings,
                                       uint16_t* firstChar, uint16_t* lastChar) {
  if (firstChar == nullptr || lastChar == nullptr) {
    return;
  }
  *firstChar = 0xFFFFu;
  *lastChar = 0;
  bool hasBmpMapping = false;
  bool hasSupplementaryMapping = false;
  for (const auto& entry : mappings) {
    if (entry.first <= 0xFFFFu) {
      if (!hasBmpMapping) {
        *firstChar = static_cast<uint16_t>(entry.first);
        hasBmpMapping = true;
      }
      *lastChar = static_cast<uint16_t>(entry.first);
      continue;
    }
    if (IsEncodableCmapCodePoint(entry.first)) {
      hasSupplementaryMapping = true;
    }
  }
  if (hasSupplementaryMapping) {
    *lastChar = 0xFFFFu;
  }
}

static std::vector<uint8_t> BuildHead(const FontExportMetrics& metrics, int16_t xMin, int16_t yMin,
                                      int16_t xMax, int16_t yMax, int16_t indexToLocFormat) {
  std::vector<uint8_t> table;
  WriteU16(table, 1);           // majorVersion
  WriteU16(table, 0);           // minorVersion
  WriteU32(table, 0x00010000);  // fontRevision (1.0 fixed)
  WriteU32(table, 0);           // checksumAdjustment (will be patched)
  WriteU32(table, 0x5F0F3CF5);  // magicNumber
  WriteU16(table, 0x000B);      // flags (baseline at y=0, lsb at x=0, integer ppem)
  WriteU16(table, metrics.exportUnitsPerEm);
  // created/modified timestamps (8 bytes each, set to 0)
  WriteU32(table, 0);
  WriteU32(table, 0);
  WriteU32(table, 0);
  WriteU32(table, 0);
  WriteI16(table, xMin);
  WriteI16(table, yMin);
  WriteI16(table, xMax);
  WriteI16(table, yMax);
  WriteU16(table, 0);                 // macStyle
  WriteU16(table, 8);                 // lowestRecPPEM
  WriteI16(table, 2);                 // fontDirectionHint
  WriteI16(table, indexToLocFormat);  // indexToLocFormat (0=short, 1=long)
  WriteI16(table, 0);                 // glyphDataFormat
  return table;
}

static std::vector<uint8_t> BuildHhea(const Font* font, const FontExportMetrics& metrics,
                                      uint16_t numGlyphs) {
  std::vector<uint8_t> table;
  auto upm = static_cast<int16_t>(metrics.exportUnitsPerEm);
  auto advanceWidthMax = metrics.exportUnitsPerEm;
  for (auto* glyph : font->glyphs) {
    advanceWidthMax = std::max(advanceWidthMax, RoundToU16(glyph->advance * metrics.designScale));
  }
  WriteU16(table, 1);                // majorVersion
  WriteU16(table, 0);                // minorVersion
  WriteI16(table, upm);              // ascender = unitsPerEm
  WriteI16(table, 0);                // descender
  WriteI16(table, 0);                // lineGap
  WriteU16(table, advanceWidthMax);  // advanceWidthMax (conservative)
  WriteI16(table, 0);                // minLeftSideBearing
  WriteI16(table, 0);                // minRightSideBearing
  WriteI16(table, upm);              // xMaxExtent
  WriteI16(table, 1);                // caretSlopeRise
  WriteI16(table, 0);                // caretSlopeRun
  WriteI16(table, 0);                // caretOffset
  WriteI16(table, 0);                // reserved
  WriteI16(table, 0);                // reserved
  WriteI16(table, 0);                // reserved
  WriteI16(table, 0);                // reserved
  WriteI16(table, 0);                // metricDataFormat
  WriteU16(table, numGlyphs);        // numberOfHMetrics
  return table;
}

static std::vector<uint8_t> BuildHmtx(const Font* font, const FontExportMetrics& metrics) {
  std::vector<uint8_t> table;
  // .notdef: advance=0, lsb=0
  WriteU16(table, 0);
  WriteI16(table, 0);
  // Each glyph
  for (auto* glyph : font->glyphs) {
    auto advance = RoundToU16(glyph->advance * metrics.designScale);
    WriteU16(table, advance);
    WriteI16(table, 0);  // lsb = 0
  }
  return table;
}

static std::vector<uint8_t> BuildMaxp(uint16_t numGlyphs) {
  std::vector<uint8_t> table;
  WriteU32(table, 0x00005000);  // version 0.5 (CFF)
  WriteU16(table, numGlyphs);
  return table;
}

static std::vector<uint8_t> BuildMaxpTrueType(uint16_t numGlyphs) {
  std::vector<uint8_t> table;
  WriteU32(table, 0x00010000);  // version 1.0 (TrueType)
  WriteU16(table, numGlyphs);   // numGlyphs
  WriteU16(table, 0);           // maxPoints
  WriteU16(table, 0);           // maxContours
  WriteU16(table, 0);           // maxCompositePoints
  WriteU16(table, 0);           // maxCompositeContours
  WriteU16(table, 1);           // maxZones
  WriteU16(table, 0);           // maxTwilightPoints
  WriteU16(table, 0);           // maxStorage
  WriteU16(table, 0);           // maxFunctionDefs
  WriteU16(table, 0);           // maxInstructionDefs
  WriteU16(table, 0);           // maxStackElements
  WriteU16(table, 0);           // maxSizeOfInstructions
  WriteU16(table, 0);           // maxComponentElements
  WriteU16(table, 0);           // maxComponentDepth
  return table;
}

static std::vector<uint8_t> BuildName(const std::string& familyName) {
  // Encode familyName as UTF-16BE
  std::vector<uint8_t> utf16Name;
  for (char c : familyName) {
    WriteU8(utf16Name, 0);
    WriteU8(utf16Name, static_cast<uint8_t>(c));
  }
  uint16_t nameLength = static_cast<uint16_t>(utf16Name.size());

  std::vector<uint8_t> table;
  WriteU16(table, 0);  // format
  WriteU16(table, 4);  // count (4 name records)
  // stringOffset: 6 + 4*12 = 54
  uint16_t stringOffset = 6 + 4 * 12;
  WriteU16(table, stringOffset);

  // All 4 records point to the same string: familyName
  // Name IDs: 1 (family), 2 (subfamily), 4 (full name), 6 (PostScript name)
  uint16_t nameIDs[] = {1, 2, 4, 6};
  for (auto nameID : nameIDs) {
    WriteU16(table, 3);       // platformID (Windows)
    WriteU16(table, 1);       // encodingID (BMP)
    WriteU16(table, 0x0409);  // languageID (English US)
    WriteU16(table, nameID);
    WriteU16(table, nameLength);  // length
    WriteU16(table, 0);           // offset into string storage
  }

  // String storage
  if (!AppendFontBytes(table, utf16Name)) {
    return {};
  }
  return table;
}

static std::vector<uint8_t> BuildPost() {
  std::vector<uint8_t> table;
  WriteU32(table, 0x00030000);  // version 3.0
  WriteU32(table, 0);           // italicAngle
  WriteI16(table, 0);           // underlinePosition
  WriteI16(table, 0);           // underlineThickness
  WriteU32(table, 0);           // isFixedPitch
  WriteU32(table, 0);           // minMemType42
  WriteU32(table, 0);           // maxMemType42
  WriteU32(table, 0);           // minMemType1
  WriteU32(table, 0);           // maxMemType1
  return table;
}

// --- Bitmap font table builders ---

static std::vector<uint8_t> BuildPlaceholderGlyf(uint16_t numGlyphs) {
  // Build a minimal glyf table with a single-point contour for each glyph. A truly empty
  // glyph (numberOfContours=0) gets optimized away by WOFF2 encoders and fonttools, causing
  // OTS to report "glyf: zero-length table". A single degenerate contour satisfies OTS while
  // being invisible (zero-area). CBDT bitmaps take rendering priority over glyf outlines.
  std::vector<uint8_t> table;
  for (uint16_t i = 0; i < numGlyphs; i++) {
    WriteI16(table, 1);  // numberOfContours = 1
    WriteI16(table, 0);  // xMin
    WriteI16(table, 0);  // yMin
    WriteI16(table, 0);  // xMax
    WriteI16(table, 0);  // yMax
    // Simple glyph data:
    WriteU16(table, 0);    // endPtsOfContours[0] = 0 (1 point)
    WriteU16(table, 0);    // instructionLength = 0
    WriteU8(table, 0x31);  // flags: ON_CURVE | X_IS_SAME | Y_IS_SAME (delta 0,0 — no bytes)
    // X_SHORT=0 + X_IS_SAME=1 means x delta=0 with no data bytes.
    // Y_SHORT=0 + Y_IS_SAME=1 means y delta=0 with no data bytes.
  }
  return table;
}

static std::vector<uint8_t> BuildLoca(uint16_t numGlyphs) {
  // Short format loca: (numGlyphs + 1) uint16 entries.
  // Each glyph in BuildPlaceholderGlyf is 15 bytes. Short loca stores offset/2.
  // Pad each glyph to 16 bytes (even) so offset/2 is exact.
  // Actually, use long format loca (uint32 offsets) to avoid padding issues.
  // Wait — head.indexToLocFormat must match. We set it to 0 (short). Let's use long (1).
  // For simplicity: use long format loca (4 bytes per entry), 15 bytes per glyph.
  std::vector<uint8_t> table;
  for (uint16_t i = 0; i <= numGlyphs; i++) {
    WriteU32(table, static_cast<uint32_t>(i) * 15);
  }
  return table;
}

static std::vector<uint8_t> BuildCBDT(const Font* font, const FontExportMetrics& metrics) {
  std::vector<uint8_t> table;
  // Header
  WriteU16(table, 3);  // majorVersion
  WriteU16(table, 0);  // minorVersion

  // For each glyph: format 17 data (smallGlyphMetrics + dataLen + PNG bytes)
  for (auto* glyph : font->glyphs) {
    const Image* image = glyph->image;
    auto resources = ScopedImageResourceCache::Current();
    ImageResourceLimits limits = {};
    auto resource = resources->resolve(image, ImageConsumer::BitmapGlyph, limits, nullptr,
                                       ScopedImageResourceCache::CurrentDocument());
    if (resource->state != ResourceState::Ready || resource->mimeType != "image/png" ||
        resource->encodedData == nullptr || resource->encodedData->size() > UINT32_MAX) {
      return {};
    }
    const uint8_t* pngBytes = resource->encodedData->bytes();
    size_t pngSize = resource->encodedData->size();
    auto width = static_cast<uint8_t>(std::min(resource->width, 255));
    auto height = static_cast<uint8_t>(std::min(resource->height, 255));

    // SmallGlyphMetrics BearingY: distance from bitmap top to baseline (positive = above).
    // Setting BearingY = ppem - offset.y places the bitmap at em-box top when offset=0,
    // which aligns with cssTop = posY in the HTML emitter (span box starts at posY, no overflow).
    // Formula: bitmap_top = cssTop + fontSize - BearingY*(fontSize/ppem) = posY + offset.y*scale.
    auto bearingX = static_cast<int8_t>(std::clamp(
        static_cast<int>(std::round(glyph->offset.x * metrics.bitmapMetricScale)), -128, 127));
    int ppem = metrics.bitmapPpem;
    auto bearingY = static_cast<int8_t>(
        std::clamp(static_cast<int>(std::round(ppem - glyph->offset.y * metrics.bitmapMetricScale)),
                   -128, 127));
    auto advance = static_cast<uint8_t>(
        std::min(static_cast<int>(std::round(glyph->advance * metrics.bitmapMetricScale)), 255));

    // SmallGlyphMetrics (5 bytes)
    WriteU8(table, height);
    WriteU8(table, width);
    WriteI8(table, bearingX);
    WriteI8(table, bearingY);
    WriteU8(table, advance);

    // dataLen (uint32 big-endian)
    WriteU32(table, static_cast<uint32_t>(pngSize));

    // Raw PNG data
    if (!ReserveFontBytes(table.size(), pngSize)) {
      return {};
    }
    table.insert(table.end(), pngBytes, pngBytes + pngSize);
  }

  return table;
}

static std::vector<uint8_t> BuildCBLC(const Font* font, const FontExportMetrics& metrics,
                                      uint16_t numGlyphs) {
  std::vector<uint8_t> table;

  // CBLC Header (8 bytes)
  WriteU16(table, 3);  // majorVersion
  WriteU16(table, 0);  // minorVersion
  WriteU32(table, 1);  // numSizes

  // BitmapSize record (48 bytes)
  // We need to compute the offset to the IndexSubTableArray.
  // BitmapSize starts at offset 8, is 48 bytes. IndexSubTableArray follows at offset 56.
  uint32_t indexSubTableArrayOffset = 56;

  // IndexSubTableArray (8 bytes) + IndexSubTable1 header (8 bytes) + offsets
  uint16_t glyphCount = numGlyphs - 1;  // exclude .notdef
  // IndexSubTable1 data: (glyphCount + 1) uint32 offsets
  uint32_t indexSubTable1DataSize = (static_cast<uint32_t>(glyphCount) + 1) * 4;
  uint32_t indexTablesSize = 8 + 8 + indexSubTable1DataSize;  // array entry + header + offsets

  WriteU32(table, indexSubTableArrayOffset);
  WriteU32(table, indexTablesSize);
  WriteU32(table, 1);  // numberOfIndexSubTables
  WriteU32(table, 0);  // colorRef

  // sbitLineMetrics hori (12 bytes) - all zeros
  for (int i = 0; i < 12; i++) {
    WriteU8(table, 0);
  }
  // sbitLineMetrics vert (12 bytes) - all zeros
  for (int i = 0; i < 12; i++) {
    WriteU8(table, 0);
  }

  WriteU16(table, 1);                                     // startGlyphIndex
  WriteU16(table, static_cast<uint16_t>(numGlyphs - 1));  // endGlyphIndex

  WriteU8(table, metrics.bitmapPpem);  // ppemX
  WriteU8(table, metrics.bitmapPpem);  // ppemY
  WriteU8(table, 32);                  // bitDepth (RGBA)
  WriteU8(table, 0x01);                // flags (horizontal)

  // IndexSubTableArray entry (8 bytes)
  WriteU16(table, 1);                                     // firstGlyphIndex
  WriteU16(table, static_cast<uint16_t>(numGlyphs - 1));  // lastGlyphIndex
  // additionalOffsetToIndexSubtable: offset from start of IndexSubTableArray to IndexSubTable
  // The IndexSubTableArray itself is 8 bytes, so the IndexSubTable starts right after.
  WriteU32(table, 8);

  // IndexSubTable header (8 bytes)
  WriteU16(table, 1);   // indexFormat = 1 (variable metrics, 4-byte offsets)
  WriteU16(table, 17);  // imageFormat = 17 (small metrics + PNG)
  // imageDataOffset: offset into CBDT where first glyph data starts (after CBDT header = 4 bytes)
  WriteU32(table, 4);

  // IndexSubTable1 data: (glyphCount + 1) uint32 offsets relative to imageDataOffset
  // Each glyph's data: 5 bytes metrics + 4 bytes dataLen + PNG size
  uint32_t currentOffset = 0;
  for (uint16_t i = 0; i < glyphCount; i++) {
    WriteU32(table, currentOffset);

    const Image* image = font->glyphs[i]->image;
    auto resources = ScopedImageResourceCache::Current();
    ImageResourceLimits limits = {};
    auto resource = resources->resolve(image, ImageConsumer::BitmapGlyph, limits, nullptr,
                                       ScopedImageResourceCache::CurrentDocument());
    if (resource->state != ResourceState::Ready || resource->mimeType != "image/png" ||
        resource->encodedData == nullptr || resource->encodedData->size() > UINT32_MAX - 9) {
      return {};
    }
    size_t glyphSize = 9 + resource->encodedData->size();
    if (currentOffset > UINT32_MAX - glyphSize) {
      return {};
    }
    currentOffset += static_cast<uint32_t>(glyphSize);
  }
  // Final offset marking end of last glyph's data
  WriteU32(table, currentOffset);

  return table;
}

// --- SFNT assembly ---

struct TableEntry {
  char tag[5];
  std::vector<uint8_t> data;
};

static bool CompareTableEntries(const TableEntry& a, const TableEntry& b) {
  return strcmp(a.tag, b.tag) < 0;
}

static std::vector<uint8_t> AssembleSFNT(std::vector<TableEntry>& tables, bool isTrueType) {
  // Sort tables alphabetically by tag
  std::sort(tables.begin(), tables.end(), CompareTableEntries);

  uint16_t numTables = static_cast<uint16_t>(tables.size());
  // searchRange = (2^floor(log2(numTables))) * 16
  uint16_t entryPower = 1;
  uint16_t entrySelector = 0;
  while (entryPower * 2 <= numTables) {
    entryPower *= 2;
    entrySelector++;
  }
  uint16_t searchRange = entryPower * 16;
  uint16_t rangeShift = numTables * 16 - searchRange;

  std::vector<uint8_t> sfnt;

  // Offset table (12 bytes)
  if (isTrueType) {
    WriteU32(sfnt, 0x00010000);  // TrueType magic
  } else {
    WriteTag(sfnt, "OTTO");  // CFF magic
  }
  WriteU16(sfnt, numTables);
  WriteU16(sfnt, searchRange);
  WriteU16(sfnt, entrySelector);
  WriteU16(sfnt, rangeShift);

  // Calculate table offsets
  size_t recordsStart = 12;
  size_t dataStart = recordsStart + numTables * 16;
  // Align data start to 4 bytes (already is since 12 + N*16 is always divisible by 4)

  // Compute offsets for each table
  if (!ReserveFontStorage(numTables, sizeof(uint32_t))) {
    return {};
  }
  std::vector<uint32_t> offsets(numTables);
  uint32_t currentOffset = static_cast<uint32_t>(dataStart);
  for (size_t i = 0; i < numTables; i++) {
    if (tables[i].data.size() > UINT32_MAX ||
        currentOffset > UINT32_MAX - static_cast<uint32_t>(tables[i].data.size())) {
      return {};
    }
    offsets[i] = currentOffset;
    currentOffset += static_cast<uint32_t>(tables[i].data.size());
    // 4-byte align
    currentOffset = (currentOffset + 3) & ~3u;
  }

  // Write table records
  for (size_t i = 0; i < numTables; i++) {
    WriteTag(sfnt, tables[i].tag);
    uint32_t checksum = CalcChecksum(tables[i].data.data(), tables[i].data.size());
    WriteU32(sfnt, checksum);
    WriteU32(sfnt, offsets[i]);
    WriteU32(sfnt, static_cast<uint32_t>(tables[i].data.size()));
  }

  // Write table data
  for (size_t i = 0; i < numTables; i++) {
    if (!AppendFontBytes(sfnt, tables[i].data)) {
      return {};
    }
    PadTo4(sfnt);
  }

  // Patch head.checksumAdjustment
  uint32_t wholeChecksum = CalcChecksum(sfnt.data(), sfnt.size());
  uint32_t adjustment = 0xB1B0AFBA - wholeChecksum;

  // Find head table offset
  for (size_t i = 0; i < numTables; i++) {
    if (strcmp(tables[i].tag, "head") == 0) {
      uint32_t headOffset = offsets[i];
      // checksumAdjustment is at byte offset 8 within head table
      if (headOffset + 11 < sfnt.size()) {
        sfnt[headOffset + 8] = static_cast<uint8_t>(adjustment >> 24);
        sfnt[headOffset + 9] = static_cast<uint8_t>(adjustment >> 16);
        sfnt[headOffset + 10] = static_cast<uint8_t>(adjustment >> 8);
        sfnt[headOffset + 11] = static_cast<uint8_t>(adjustment);
      }
      break;
    }
  }

  return sfnt;
}

// --- Public API ---

Woff2FontResult BuildWoff2FromFont(const Font* font, const std::string& fontId,
                                   const Woff2UnicodeMap* unicodeToGlyph) {
  Woff2FontResult result;
  if (font == nullptr || font->glyphs.empty()) {
    return result;
  }

  // PUA BMP segment 0xE000–0xF8FF holds 6400 codepoints. Glyphs 1..N stay mapped there so
  // fallback texts keep rendering; optional verified Unicode mappings are added to the same cmap.
  // Returning empty for larger fonts lets the caller fall back to the per-glyph <path> path.
  constexpr size_t kMaxPUAGlyphCount = 0xF900u - 0xE000u;  // 6400
  if (font->glyphs.size() > kMaxPUAGlyphCount) {
    return result;
  }

  // Detect font type: vector (path) or bitmap (image). The PAGX Glyph contract is that path and
  // image are mutually exclusive, but the importer does not enforce it. Inspect every glyph here
  // to reject fonts that mix vector and bitmap glyphs (and to reject null glyph entries) — the
  // table builders below assume a single, uniform type for the whole font, so a mismatched glyph
  // would silently corrupt either CBDT/CBLC (bitmap path) or CFF (vector path) tables.
  for (auto* glyph : font->glyphs) {
    if (glyph == nullptr) {
      return result;
    }
  }
  bool isBitmapFont = (font->glyphs[0]->image != nullptr);

  // Validate: all glyphs must be the same type. For vector fonts, glyphs without
  // a path are treated as blank/space glyphs (advance only, no outline).
  for (auto* glyph : font->glyphs) {
    if (isBitmapFont) {
      if (glyph->image == nullptr) {
        return result;
      }
    } else {
      // Vector font: a stray glyph carrying an image breaks the CFF assumption that every glyph
      // is a path. Reject so the caller falls back to the per-glyph rendering path that handles
      // mixed types correctly.
      if (glyph->image != nullptr) {
        return result;
      }
    }
  }

  auto budget = GetAllocationBudget();
  ScopedAllocationBudget allocationScope(budget);
  FontEncodingAllocation fontAllocation(budget);
  auto resources = ScopedImageResourceCache::Current();
  if (resources == nullptr) {
    resources = std::make_shared<ImageResourceCache>(budget);
  }
  ScopedImageResourceCache resourceScope(resources, ScopedImageResourceCache::CurrentContext(),
                                         ScopedImageResourceCache::CurrentDocument());
  if (fontId.size() > std::numeric_limits<size_t>::max() - 11 ||
      !ReserveFontBytes(0, fontId.size() + 11)) {
    return result;
  }
  std::string familyName = "pagx-font-" + fontId;
  uint16_t numGlyphs = static_cast<uint16_t>(font->glyphs.size() + 1);
  auto metrics = ResolveFontExportMetrics(font);
  result.unitsPerEm = metrics.exportUnitsPerEm;
  result.designScale = metrics.designScale;
  std::map<uint32_t, uint16_t> cmapMappings = {};
  BuildFontCmapMappings(font, unicodeToGlyph, &cmapMappings);
  if (cmapMappings.empty()) {
    return result;
  }
  uint16_t firstChar = 0;
  uint16_t lastChar = 0;
  ResolveOS2CharacterIndices(cmapMappings, &firstChar, &lastChar);

  std::vector<TableEntry> tables;
  if (!ReserveFontStorage(12, sizeof(TableEntry))) {
    return result;
  }
  tables.reserve(12);

  if (isBitmapFont) {
    // --- Bitmap font: TrueType with CBDT/CBLC ---

    TableEntry cbdtEntry;
    strcpy(cbdtEntry.tag, "CBDT");
    cbdtEntry.data = BuildCBDT(font, metrics);
    tables.push_back(std::move(cbdtEntry));

    TableEntry cblcEntry;
    strcpy(cblcEntry.tag, "CBLC");
    cblcEntry.data = BuildCBLC(font, metrics, numGlyphs);
    tables.push_back(std::move(cblcEntry));

    TableEntry os2Entry;
    strcpy(os2Entry.tag, "OS/2");
    os2Entry.data = BuildOS2(metrics, firstChar, lastChar);
    tables.push_back(std::move(os2Entry));

    TableEntry cmapEntry;
    strcpy(cmapEntry.tag, "cmap");
    cmapEntry.data = BuildCmap(cmapMappings);
    if (cmapEntry.data.empty()) {
      return result;
    }
    tables.push_back(std::move(cmapEntry));

    TableEntry glyfEntry;
    strcpy(glyfEntry.tag, "glyf");
    glyfEntry.data = BuildPlaceholderGlyf(numGlyphs);
    tables.push_back(std::move(glyfEntry));

    TableEntry headEntry;
    strcpy(headEntry.tag, "head");
    headEntry.data = BuildHead(metrics, 0, 0, static_cast<int16_t>(metrics.exportUnitsPerEm),
                               static_cast<int16_t>(metrics.exportUnitsPerEm),
                               1);  // 1 = long loca
    tables.push_back(std::move(headEntry));

    TableEntry hheaEntry;
    strcpy(hheaEntry.tag, "hhea");
    hheaEntry.data = BuildHhea(font, metrics, numGlyphs);
    tables.push_back(std::move(hheaEntry));

    TableEntry hmtxEntry;
    strcpy(hmtxEntry.tag, "hmtx");
    hmtxEntry.data = BuildHmtx(font, metrics);
    tables.push_back(std::move(hmtxEntry));

    TableEntry locaEntry;
    strcpy(locaEntry.tag, "loca");
    locaEntry.data = BuildLoca(numGlyphs);
    tables.push_back(std::move(locaEntry));

    TableEntry maxpEntry;
    strcpy(maxpEntry.tag, "maxp");
    maxpEntry.data = BuildMaxpTrueType(numGlyphs);
    tables.push_back(std::move(maxpEntry));

    TableEntry nameEntry;
    strcpy(nameEntry.tag, "name");
    nameEntry.data = BuildName(familyName);
    tables.push_back(std::move(nameEntry));

    TableEntry postEntry;
    strcpy(postEntry.tag, "post");
    postEntry.data = BuildPost();
    tables.push_back(std::move(postEntry));

  } else {
    // --- Vector font: CFF (existing logic) ---

    // Compute global bounding box from all glyph paths (in typographic coordinates: Y flipped)
    int16_t xMin = 0, yMin = 0, xMax = 0, yMax = 0;
    bool hasBounds = false;
    for (auto* glyph : font->glyphs) {
      if (glyph->path == nullptr || glyph->path->isEmpty()) {
        continue;
      }
      auto& points = glyph->path->points();
      for (auto& pt : points) {
        auto x = (pt.x + glyph->offset.x) * metrics.designScale;
        auto y = -(pt.y + glyph->offset.y) * metrics.designScale;
        auto px = ClampToI16(std::floor(x));
        auto py = ClampToI16(std::floor(y));
        auto pxMax = ClampToI16(std::ceil(x));
        auto pyMax = ClampToI16(std::ceil(y));
        if (!hasBounds) {
          xMin = std::min(px, pxMax);
          yMin = std::min(py, pyMax);
          xMax = std::max(px, pxMax);
          yMax = std::max(py, pyMax);
          hasBounds = true;
        } else {
          xMin = std::min({xMin, px, pxMax});
          yMin = std::min({yMin, py, pyMax});
          xMax = std::max({xMax, px, pxMax});
          yMax = std::max({yMax, py, pyMax});
        }
      }
    }

    TableEntry cffEntry;
    strcpy(cffEntry.tag, "CFF ");
    cffEntry.data = BuildCFF(font, familyName, metrics);
    if (cffEntry.data.empty()) {
      return result;
    }
    tables.push_back(std::move(cffEntry));

    TableEntry os2Entry;
    strcpy(os2Entry.tag, "OS/2");
    os2Entry.data = BuildOS2(metrics, firstChar, lastChar);
    tables.push_back(std::move(os2Entry));

    TableEntry cmapEntry;
    strcpy(cmapEntry.tag, "cmap");
    cmapEntry.data = BuildCmap(cmapMappings);
    if (cmapEntry.data.empty()) {
      return result;
    }
    tables.push_back(std::move(cmapEntry));

    TableEntry headEntry;
    strcpy(headEntry.tag, "head");
    headEntry.data = BuildHead(metrics, xMin, yMin, xMax, yMax, 1);
    tables.push_back(std::move(headEntry));

    TableEntry hheaEntry;
    strcpy(hheaEntry.tag, "hhea");
    hheaEntry.data = BuildHhea(font, metrics, numGlyphs);
    tables.push_back(std::move(hheaEntry));

    TableEntry hmtxEntry;
    strcpy(hmtxEntry.tag, "hmtx");
    hmtxEntry.data = BuildHmtx(font, metrics);
    tables.push_back(std::move(hmtxEntry));

    TableEntry maxpEntry;
    strcpy(maxpEntry.tag, "maxp");
    maxpEntry.data = BuildMaxp(numGlyphs);
    tables.push_back(std::move(maxpEntry));

    TableEntry nameEntry;
    strcpy(nameEntry.tag, "name");
    nameEntry.data = BuildName(familyName);
    tables.push_back(std::move(nameEntry));

    TableEntry postEntry;
    strcpy(postEntry.tag, "post");
    postEntry.data = BuildPost();
    tables.push_back(std::move(postEntry));
  }

  // Assemble SFNT
  std::vector<uint8_t> ttfData = AssembleSFNT(tables, isBitmapFont);
  if (budget->failed() || ttfData.empty()) {
    return {};
  }
  auto writtenUnitsPerEm = ReadHeadUnitsPerEm(ttfData);
  if (writtenUnitsPerEm < MinOpenTypeUnitsPerEm || writtenUnitsPerEm > MaxOpenTypeUnitsPerEm) {
    return result;
  }
  result.unitsPerEm = writtenUnitsPerEm;

  // Compress to WOFF2. Disable transforms for bitmap fonts because the glyf table transform
  // eliminates empty glyph outlines, producing a zero-length table that OTS rejects.
  woff2::WOFF2Params params;
  params.allow_transforms = !isBitmapFont;
  size_t maxSize =
      woff2::MaxWOFF2CompressedSize(ttfData.data(), ttfData.size(), params.extended_metadata);
  maxSize = std::min(maxSize, budget->remaining(AllocationKind::EncodedBytes));
  AllocationReservation encoded(budget, AllocationKind::EncodedBytes);
  auto outputStorage =
      std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  if (maxSize == 0 || !encoded.resize(maxSize) || !outputStorage->resize(maxSize)) {
    budget->reject("font output allocation quota exhausted");
    return {};
  }
  std::vector<uint8_t> woff2Buf(maxSize);
  size_t woff2Size = maxSize;
  if (!woff2::ConvertTTFToWOFF2(ttfData.data(), ttfData.size(), woff2Buf.data(), &woff2Size,
                                params)) {
    return result;
  }
  if (woff2Size > maxSize || !encoded.resize(woff2Size)) {
    budget->reject("font output exceeds allocation quota");
    return {};
  }
  woff2Buf.resize(woff2Size);
  encoded.commit();
  result.woff2Data = std::move(woff2Buf);
  result.storage = std::move(outputStorage);
  result.familyName = familyName;
  if (unicodeToGlyph != nullptr) {
    auto maxGlyph = static_cast<uint16_t>(font->glyphs.size());
    for (const auto& entry : *unicodeToGlyph) {
      auto code = entry.first;
      auto glyph = entry.second;
      if (!IsMappableCmapCodePoint(code) || glyph == 0 || glyph > maxGlyph) {
        continue;
      }
      result.unicodeToGlyph[code] = glyph;
      if (result.glyphToUnicode.find(glyph) == result.glyphToUnicode.end()) {
        result.glyphToUnicode[glyph] = code;
      }
    }
  }
  return result;
}

}  // namespace pagx
