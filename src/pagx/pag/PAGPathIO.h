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
//  or required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" basis, without WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions and
//  limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include "codec/utils/DecodeStream.h"
#include "codec/utils/EncodeStream.h"
#include "pagx/nodes/PathData.h"

namespace pagx {

// Path IO (§7). Degenerate records are shared by grid and float coordinate columns.

/**
 * Returns the step exponent for a path quantized at the given maximum display scale
 * (spec §7.2): e = max(0, ceil(log2(scale))), clamped to 255. The step is 0.05 * 2^-e, so
 * scale <= 1 keeps the legacy 0.05 grid.
 */
uint8_t ComputeStepExponent(float maxDisplayScale);

/**
 * Writes a PathData with the given step exponent (spec §7.2): verb count varuint, step
 * exponent u8, 4-bit records, byte alignment, then either packed grid coordinates or
 * exact float32 coordinates (record prefix 15). Glyph outlines request exponent 0.
 */
void WritePAGPath(pag::EncodeStream* stream, const PathData* path, uint8_t stepExponent);

/**
 * Reads a path written by WritePAGPath into the target node. Returns false when the path
 * is malformed (unknown record); the caller decides whether the owning tag still makes
 * sense to keep.
 */
bool ReadPAGPath(pag::DecodeStream* stream, PathData* path);

}  // namespace pagx
