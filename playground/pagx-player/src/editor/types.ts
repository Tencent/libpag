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

// Shared data-only shape for the editor's line-range consumers. Kept in its own module so the
// source editor, context menu and player can agree on the field set without a runtime dependency
// cycle; these declarations are erased at build time.

/** A 1-based inclusive line range mirrored from a node's source span, or null to clear. */
export interface LineRange {
    startLine: number;
    endLine: number;
}
