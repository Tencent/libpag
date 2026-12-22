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

#include "pagx/HTMLExporter.h"
#include "pagx/types/Rect.h"

namespace pagx {

/**
 * A single, fully bounded design snapshot. Prepare runs layout once. Render the returned paint
 * scopes on the host device, then call toData on a worker to build a self-contained HTML ZIP.
 * The document must outlive the page and must not be mutated while the page is in use.
 * Frame selection is explicit: by default the snapshot's entire canvas is the page.
 */
class HTMLD2CPage {
 public:
  struct Asset {
    // Paint only this subtree in its parent's coordinates, including the layer's transform and
    // alpha. It can be a paint-only view of source, excluding editable text or child layers.
    const Layer* layer = nullptr;
    const Layer* source = nullptr;
    std::vector<const Layer*> instances = {};
    Rect bounds = {};
  };
  struct Raster {
    std::shared_ptr<Data> png = nullptr;
    // Actual pixel coverage in the same design coordinates as Asset::bounds, including outsets.
    Rect bounds = {};
  };

  static std::unique_ptr<HTMLD2CPage> Prepare(PAGXDocument& document, const HTMLD2COptions& options,
                                              std::string* error);
  virtual ~HTMLD2CPage() = default;
  virtual const std::vector<Asset>& assets() const = 0;
  // Supply one raster per asset, in order. Incomplete pages fail instead of publishing empty slots.
  virtual std::shared_ptr<Data> toData(const std::vector<Raster>& rasters, HTMLD2CReport* report,
                                       std::string* error) = 0;
};

}  // namespace pagx
