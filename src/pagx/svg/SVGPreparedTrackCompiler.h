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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <memory>
#include <string>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/types/PathVerb.h"

namespace pagx {

class SVGExportSession;
struct SVGFrameSnapshot;

/** Owns the output topology needed to serialize and reconstruct one numeric attribute. */
struct SVGPreparedAttributeContext {
  std::vector<PathVerb> verbs = {};
  size_t first = 0;
  size_t count = 0;
};

using SVGPreparedNumericSerializer = bool (*)(const std::vector<double>& values,
                                              std::string* result, void* context);
using SVGPreparedNumericParser = bool (*)(const std::string& value, std::vector<double>* result,
                                          void* context);

/** Carries one proved output attribute, including its actual target and serialization topology. */
struct SVGPreparedAttributeTrack {
  std::string attributeName = {};
  std::string outputIdentity = {};
  std::string transformType = {};
  bool additiveReplace = true;
  SVGPreparedNumericSerializer serializer = nullptr;
  SVGPreparedNumericParser parser = nullptr;
  std::shared_ptr<SVGPreparedAttributeContext> context = nullptr;
  SVGCompiledNumericTrack track = {};
};

/** One SVG transform operation in the absolute source-to-leaf representation. */
using SVGPreparedTransformPart = SVGCompiledTransformPart;

enum class SVGPreparedPrimitiveHost { None, Rectangle, Ellipse };

/** One immutable source-owned leaf and all proved attributes attached to its stable identity. */
struct SVGPreparedCompiledRecord {
  SVGPreparedLeafKey key = {};
  size_t sourceGlyphOrdinal = 0;
  tgfx::VectorDrawOp prototype = {};
  std::shared_ptr<const SVGFrameSnapshot> prototypeFrame = nullptr;
  SVGCompiledNumericTrack geometry = {};
  std::vector<PathVerb> geometryVerbs = {};
  SVGCompiledNumericTrack transform = {};
  std::vector<SVGPreparedTransformPart> transformParts = {};
  SVGCompiledNumericTrack paint = {};
  SVGCompiledNumericTrack opacity = {};
  SVGCompiledNumericTrack strokeWidth = {};
  SVGCompiledNumericTrack strokeDashOffset = {};
  std::vector<SVGPreparedAttributeTrack> gradientParams = {};
  std::vector<SVGPreparedAttributeTrack> attributes = {};
  SVGCompiledTrack visibilityGate = {};
  SVGPreparedPrimitiveHost primitiveHost = SVGPreparedPrimitiveHost::None;
  bool originalGeometry = true;
  bool strokeCoverage = false;
  bool pathEffectApplied = false;
  bool layerAlphaIncluded = false;
};

/** Owns finite prototypes and the continuously proved records for one actual source layer. */
struct SVGPreparedTrackPlan {
  std::string layerPath = {};
  std::shared_ptr<const SVGFrameSnapshot> initialFrame = nullptr;
  std::vector<SVGPreparedCompiledRecord> records = {};
  tgfx::Rect fullTimeBounds = tgfx::Rect::MakeEmpty();
  bool validEmpty = false;
};

/** Compiles actual prepared leaves without modifying the template or replacing the source runtime. */
bool CompileSVGPreparedTracks(SVGExportSession* session, const std::string& layerPath,
                              const SVGExportOptions& options,
                              std::shared_ptr<SVGExportBudget> budget, SVGPreparedTrackPlan* result,
                              std::vector<std::string>* warnings = nullptr);

/** Serializes path controls against the fixed source command topology retained by context. */
bool SerializeSVGPreparedPath(const std::vector<double>& values, std::string* result,
                              void* context);

/** Rebuilds serialized path controls and rejects a changed or inconsistent command topology. */
bool ParseSVGPreparedPath(const std::string& value, std::vector<double>* result, void* context);

/** Serializes one explicit numeric attribute range without narrowing document clock precision. */
bool SerializeSVGPreparedNumbers(const std::vector<double>& values, std::string* result,
                                 void* context);

/** Reconstructs numeric attributes and rejects incomplete or non-finite output. */
bool ParseSVGPreparedNumbers(const std::string& value, std::vector<double>* result, void* context);

/** Serializes one normalized sRGB color while keeping its alpha on a separately compiled track. */
bool SerializeSVGPreparedColor(const std::vector<double>& values, std::string* result,
                               void* context);

/** Reconstructs normalized sRGB components from the actual emitted color syntax. */
bool ParseSVGPreparedColor(const std::string& value, std::vector<double>* result, void* context);

}  // namespace pagx
