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

#include <unordered_map>
#include <unordered_set>
#include "pagx/HTMLD2COptions.h"
#include "pagx/PAGXDocument.h"
#include "pagx/html/d2c/D2CNode.h"
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Color.h"
#include "pagx/types/LayerPlacement.h"

namespace pagx::d2c {

const std::string& Metadata(const Node* node, const std::string& key);
template <typename T>
const T* First(const std::vector<Element*>& elements, NodeType type) {
  for (auto* element : elements) {
    if (element && element->nodeType() == type) return static_cast<const T*>(element);
  }
  return nullptr;
}

bool FlowItem(const Layer* layer);
inline HTMLD2CFit PageFit(HTMLD2CFit fit, float width) {
  if (fit != HTMLD2CFit::Auto) return fit;
  return width <= 750 ? HTMLD2CFit::Rem : HTMLD2CFit::Scale;
}
bool HasInteraction(const Layer* layer);
bool Translation(const Matrix& matrix);
Rect MapBounds(const Matrix& matrix, const Rect& bounds);
std::optional<Rect> GeometryBounds(const Element* element);
std::string Number(double value, int precision = 2);
std::string Pixels(double value);
std::string Alpha(float value);
std::string MatrixCSS(const Matrix& matrix);
float BlurRadius(float x, float y);
std::string PaintColor(const Color& color, float alpha = 1);
std::string FirstColor(const Node* owner, const ColorSource* source, float alpha);
std::string PaintValue(const Node* owner, const ColorSource* source, float alpha, const Rect& box,
                       HTMLD2CFrameReport* diagnostics = nullptr);
bool IsGeometry(NodeType type);
const Element* FirstGeometry(const Layer* layer);
const Layer* PaintSource(const Layer* layer);
std::string SlugClass(const std::string& name);
void Flowify(D2CNode& node, bool root, HTMLD2CFrameReport& report);
void Annotate(D2CNode& page);

struct Child {
  const Layer* layer = nullptr;
  bool inLayout = false;
};
struct Expanded {
  std::vector<Child> children = {};
  const Layer* layout = nullptr;
  bool clip = false;
};
struct Stats {
  bool text = false;
  bool images = false;
  bool graphics = false;
  bool keepStructure = false;
  bool themed = false;
};

class Converter {
 public:
  Converter(const PAGXDocument& document, const HTMLD2COptions& options, float minScale = 0);
  std::vector<Frame> frames(std::string* error);
  bool validatePaths(const Layer* root, std::string* error) const;
  void selectPage(const Layer* root);
  D2CNode buildPage(const Frame& frame, HTMLD2CFrameReport& report);
  Frame drawingFrame(const Frame& frame) const;
  const Layer* sourceRoot(const Layer* drawingRoot, HTMLD2CFrameReport& report) const;
  Rect localBounds(const Layer* layer);
  void measurePaintPhase(const Layer* view);
  Rect parentBounds(const Layer* layer, bool maskAware = false);
  const Expanded& expand(const Layer* layer);
  Matrix placement(const Layer* layer) const;
  bool visible(const Layer* layer) const;
  const char* omitted(const Layer* layer) const;
  bool canReflow() const {
    return staticLayout;
  }
  const std::vector<std::string>& coverageDiagnostics() const {
    return coverageNotes;
  }
  size_t conflicts = 0;
  size_t occludedCount() const {
    return occluded.size();
  }

 private:
  const PAGXDocument& doc;
  const HTMLD2COptions& options;
  float minimumScale = 0;
  struct CoverageCandidate {
    const Layer* upper = nullptr;
    size_t note = 0;
  };
  std::unordered_map<const Layer*, CoverageCandidate> candidates = {};
  bool design = false;
  bool staticLayout = true;
  std::unordered_set<const Layer*> masks = {};
  std::optional<const Layer*> pageRoot = {};
  std::unordered_set<const Layer*> occluded = {};
  std::vector<std::string> coverageNotes = {};
  std::unordered_map<const Layer*, Expanded> expanded = {};
  std::unordered_map<const Layer*, Rect> bounds = {};
  std::unordered_map<const Layer*, Rect> extents = {};
  std::unordered_map<const Layer*, Stats> statistics = {};
  std::unordered_map<const Layer*, const Node*> sourceParents = {};
  const Layer* clipOwner(const Layer* layer) const;
  std::unordered_set<const Layer*> building = {};
  std::vector<const Layer*> instances = {};
  std::shared_ptr<PAGXDocument> paintScopes = {};
  HTMLD2CFrameReport* diagnostics = nullptr;
  Stats stats(const Layer* layer);
  bool paintsPixels(const Layer* layer, size_t depth = 0);
  bool imageSlot(const Layer* layer, const Stats& counts);
  void build(std::vector<D2CNode>& out, const Layer* layer, bool flow, Point offset,
             float parentWidth);
  void buildLayer(std::vector<D2CNode>& out, const Layer* layer, bool flow, Point offset,
                  float parentWidth);
  bool applyMask(D2CNode& node, const Layer* layer, const Rect& bounds);
  D2CNode maskedAsset(const Layer* layer, bool flow, Point offset);
  void buildContents(D2CNode& node, const Layer* layer, Point offset, bool splitPaint,
                     bool expandComposition);
  void reconcileLayout(D2CNode& node, const Expanded& expanded, size_t first);
  std::string flowPaintedContent(D2CNode& node, const Expanded& expanded, size_t first, size_t end);
  Style containerPaint(const Layer* layer, const Rect& bounds, bool separatePaint);
  void buildPaintPhase(std::vector<D2CNode>& out, const Layer* layer, LayerPlacement phase,
                       Point offset, float parentWidth);
  D2CNode base(const Layer* layer, Kind kind, bool flow, Point offset);
  Style paint(const Layer* layer, const Rect& box, bool shape);
  bool graphic(D2CNode& node, const Layer* layer, const Stats& counts, Point offset);
  void imageSource(D2CNode& node, const Layer* layer);
  bool textNode(D2CNode& node, const Layer* layer, float parentWidth);
  std::optional<SvgContent> svg(const Layer* layer);
  Style maskStyle(const Layer* layer, const Rect& bounds);
  bool isBoxMask(const Layer* layer, const Rect& bounds);
  Rect subtreeExtent(const Layer* layer);
  void resetPage();
  void cull(const Layer* root);
  void cullScaled(D2CNode& parent);
};

}  // namespace pagx::d2c
