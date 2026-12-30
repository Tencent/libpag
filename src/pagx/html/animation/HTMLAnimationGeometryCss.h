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

#include <cstddef>
#include <string>
#include <unordered_map>
#include "pagx/nodes/Keyframe.h"
#include "pagx/types/Matrix.h"

namespace pagx {

class Channel;
class Path;

namespace html_animation {

struct BundleChannelSet;
struct DomTargetBundle;
struct BundleTimingInfo;

/**
 * Rebuilds a Path's SVG `d` with its animated point channels applied at `frame`, then baked through
 * `transform`. `chSet` supplies the frame rate and trailing-spring policy for channel evaluation.
 * `transform` is the mask matrix composed with the flattened Group's, which is why the path's own
 * placement (`maskMatrix * pathLocal`) is applied inside this function.
 */
std::string RebuildAnimatedPathSVGString(const Path* pathNode,
                                         const std::unordered_map<size_t, const Channel*>& xChs,
                                         const std::unordered_map<size_t, const Channel*>& yChs,
                                         Frame frame, const BundleChannelSet& chSet,
                                         const Matrix& transform = {});

/**
 * The transform a rebuilt path carries: the mask's own matrix, then the flattened Group's. A
 * clip-path has no matrix of its own, so both have to be baked into the generated coordinates.
 */
Matrix PathRebuildMatrix(const BundleChannelSet& chSet);

// Adds intermediate path stops where interpolating the endpoint outlines loses radius constraints.
void PlanRectanglePathStops(const DomTargetBundle& bundle, const BundleTimingInfo& timing,
                            BundleChannelSet& channels);

/**
 * Emits the outline / box declarations of one frame. `movesExtent` reports whether a declaration can
 * push the painted geometry past the static bounding box: the hosting <svg> is sized for the static
 * paint, so the weaving pass has to lift its clipping.
 */
void EmitGeometryCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                            const std::string& tagName, Frame t, std::string& decls,
                            bool& needsZeroOrigin, bool& movesExtent);

}  // namespace html_animation
}  // namespace pagx
